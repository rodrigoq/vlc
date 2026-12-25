/*****************************************************************************
 * thumbnailer.cpp : video thumbnails for the seek slider
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software Foundation,
 * Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "managers/thumbnailer.hpp"
#include "input_manager.hpp"

#include <vlc_codec.h>
#include <vlc_demux.h>
#include <vlc_es_out.h>
#include <vlc_image.h>
#include <vlc_input_item.h>
#include <vlc_meta.h>
#include <vlc_modules.h>
#include <vlc_picture_fifo.h>
#include <vlc_stream.h>

#include <QList>
#include <QMutexLocker>
#include <QTransform>

#include <functional>

namespace {
    /* Give up on a position after this time without any picture */
    vlc_tick_t const PICTURE_TIMEOUT = 5 * CLOCK_FREQ;
    /* Maximum time spent decoding from the key frame to the exact picture */
    vlc_tick_t const REFINE_TIMEOUT = 700000;
    /* A picture this much after the requested time is good enough */
    vlc_tick_t const LATE_TOLERANCE = CLOCK_FREQ;
    /* Maximum time spent looking for the video track */
    vlc_tick_t const OPEN_TIMEOUT = 2 * CLOCK_FREQ;
    /* Release the decoder and the file when unused */
    unsigned long const IDLE_TIMEOUT = 30000; /* ms */

    int const CACHE_SIZE = 32 * 1024; /* KiB */
}

struct es_out_id_t
{
    es_format_t fmt;
};

/*****************************************************************************
 * MediaReader: demuxer and video decoder for one file, without any output
 *****************************************************************************/
class MediaReader
{
public:
    MediaReader( intf_thread_t *, const std::function<bool()> &aborted );
    ~MediaReader() { close(); }

    bool open( const QByteArray &uri );
    void close();

    bool seek( vlc_tick_t time, float position );
    /* Next decoded picture, NULL if there is none before the deadline */
    picture_t *nextPicture( vlc_tick_t deadline );
    QImage convert( picture_t *, const QSize &box );
    vlc_tick_t streamTime( const picture_t *p_pic ) const
    {
        return p_pic->date - firstPcr;
    }

    QByteArray uri; /* of the media, even if it could not be opened */
    bool b_opened;

private:
    static es_out_id_t *EsAdd( es_out_t *, const es_format_t * );
    static int EsSend( es_out_t *, es_out_id_t *, block_t * );
    static void EsDel( es_out_t *, es_out_id_t * );
    static int EsControl( es_out_t *, int, va_list );
    static void EsDestroy( es_out_t * ) {}
    static MediaReader *get( es_out_t *out )
    {
        return reinterpret_cast<MediaReader *>( out->p_sys );
    }

    static int UpdateFormat( decoder_t * );
    static picture_t *NewPicture( decoder_t * );
    static int QueuePicture( decoder_t *, picture_t * );

    decoder_t *createDecoder( const es_format_t *, bool b_packetizer );
    void deleteDecoder( decoder_t *& );
    void deleteDecoders();
    void demuxStep();
    void packetize( block_t * );
    void decode( block_t * );
    void dropBlocks();

    intf_thread_t *p_intf;
    std::function<bool()> aborted;

    vlc_object_t *p_obj; /* parent of all the objects, holds their settings */
    demux_t *p_demux;
    es_out_t out;
    es_out_id_t *p_es; /* selected video track */
    block_t *p_blocks, **pp_blocksLast; /* demuxed but not decoded yet */

    decoder_t *p_packetizer;
    decoder_t *p_decoder;
    picture_fifo_t *p_pictures;
    image_handler_t *p_image;

    vlc_tick_t firstPcr;
    bool b_discontinuity;
    bool b_eof;
};

MediaReader::MediaReader( intf_thread_t *_p_intf, const std::function<bool()> &_aborted )
    : b_opened( false ), p_intf( _p_intf ), aborted( _aborted ),
      p_obj( NULL ), p_demux( NULL ), p_es( NULL ),
      p_blocks( NULL ), pp_blocksLast( &p_blocks ),
      p_packetizer( NULL ), p_decoder( NULL ), p_pictures( NULL ), p_image( NULL ),
      firstPcr( VLC_TS_INVALID ), b_discontinuity( false ), b_eof( false )
{
    out.pf_add = EsAdd;
    out.pf_send = EsSend;
    out.pf_del = EsDel;
    out.pf_control = EsControl;
    out.pf_destroy = EsDestroy;
    out.p_sys = reinterpret_cast<es_out_sys_t *>( this );
}

bool MediaReader::open( const QByteArray &_uri )
{
    close();
    uri = _uri;

    p_obj = static_cast<vlc_object_t *>( vlc_object_create( p_intf, sizeof( *p_obj ) ) );
    if( p_obj == NULL )
        return false;

    /* The errors, if any, are reported by the playback */
    p_obj->obj.flags |= OBJECT_FLAGS_QUIET | OBJECT_FLAGS_NOINTERACT;

    /* The pictures are needed in main memory, and the resources of the
     * hardware decoder are better left to the playback */
    var_Create( p_obj, "avcodec-hw", VLC_VAR_STRING );
    var_SetString( p_obj, "avcodec-hw", "none" );
    /* Each additional thread delays the output by one frame */
    var_Create( p_obj, "avcodec-threads", VLC_VAR_INTEGER );
    var_SetInteger( p_obj, "avcodec-threads", 1 );
    var_Create( p_obj, "dav1d-thread-frames", VLC_VAR_INTEGER );
    var_SetInteger( p_obj, "dav1d-thread-frames", 1 );
    /* Speed matters more than quality for such small pictures */
    var_Create( p_obj, "avcodec-skiploopfilter", VLC_VAR_INTEGER );
    var_SetInteger( p_obj, "avcodec-skiploopfilter", 4 );
    var_Create( p_obj, "avcodec-fast", VLC_VAR_BOOL );
    var_SetBool( p_obj, "avcodec-fast", true );
    var_Create( p_obj, "avcodec-corrupted", VLC_VAR_BOOL );
    var_SetBool( p_obj, "avcodec-corrupted", false );
    /* Do not rebuild broken AVI indexes, nor open the other files around */
    var_Create( p_obj, "avi-index", VLC_VAR_INTEGER );
    var_SetInteger( p_obj, "avi-index", 2 );
    var_Create( p_obj, "mkv-preload-local-dir", VLC_VAR_BOOL );
    var_SetBool( p_obj, "mkv-preload-local-dir", false );

    p_pictures = picture_fifo_New();
    p_image = image_HandlerCreate( p_obj );
    if( p_pictures == NULL || p_image == NULL )
        return false;

    stream_t *p_stream = vlc_stream_NewURL( p_obj, uri.constData() );
    if( p_stream == NULL )
        return false;

    int i_scheme = uri.indexOf( "://" );
    p_demux = demux_New( p_obj, "any", uri.constData() + ( i_scheme < 0 ? 0 : i_scheme + 3 ),
                         p_stream, &out );
    if( p_demux == NULL )
    {
        vlc_stream_Delete( p_stream );
        return false;
    }

    bool b_seekable = false;
    if( demux_Control( p_demux, DEMUX_CAN_SEEK, &b_seekable ) || !b_seekable )
        return false;

    /* Some formats only declare their tracks along with the data. The clock
     * of the beginning is needed too, as it does not always start at 0. */
    vlc_tick_t deadline = mdate() + OPEN_TIMEOUT;
    while( ( p_es == NULL || firstPcr == VLC_TS_INVALID )
        && !aborted() && mdate() < deadline )
    {
        if( demux_Demux( p_demux ) != VLC_DEMUXER_SUCCESS )
            break;
        /* no need to decode, there will be a seek */
        dropBlocks();
    }
    if( firstPcr == VLC_TS_INVALID )
        firstPcr = VLC_TS_0;

    b_opened = p_es != NULL;
    return b_opened;
}

void MediaReader::close()
{
    deleteDecoders();
    if( p_demux != NULL )
    {
        demux_Delete( p_demux ); /* and the stream */
        p_demux = NULL;
    }
    dropBlocks();
    p_es = NULL;

    if( p_image != NULL )
    {
        image_HandlerDelete( p_image );
        p_image = NULL;
    }
    if( p_pictures != NULL )
    {
        picture_fifo_Delete( p_pictures );
        p_pictures = NULL;
    }
    if( p_obj != NULL )
    {
        vlc_object_release( p_obj );
        p_obj = NULL;
    }
    firstPcr = VLC_TS_INVALID;
    b_opened = false;
    b_eof = false;
    uri.clear();
}

/*** Elementary streams output, for the demuxer ***/

es_out_id_t *MediaReader::EsAdd( es_out_t *out, const es_format_t *p_fmt )
{
    MediaReader *self = get( out );

    es_out_id_t *id = new es_out_id_t;
    es_format_Copy( &id->fmt, p_fmt );
    id->fmt.i_codec = vlc_fourcc_GetCodec( p_fmt->i_cat, p_fmt->i_codec );

    if( p_fmt->i_cat == VIDEO_ES && p_fmt->i_priority >= ES_PRIORITY_SELECTABLE_MIN
     && ( self->p_es == NULL || p_fmt->i_priority > self->p_es->fmt.i_priority ) )
    {
        self->deleteDecoders();
        self->dropBlocks();
        self->p_es = id;
    }
    return id;
}

int MediaReader::EsSend( es_out_t *out, es_out_id_t *id, block_t *p_block )
{
    MediaReader *self = get( out );

    if( id == self->p_es )
        block_ChainLastAppend( &self->pp_blocksLast, p_block );
    else
        block_ChainRelease( p_block );
    return VLC_SUCCESS;
}

void MediaReader::EsDel( es_out_t *out, es_out_id_t *id )
{
    MediaReader *self = get( out );

    if( id == self->p_es )
    {
        self->deleteDecoders();
        self->dropBlocks();
        self->p_es = NULL;
    }
    es_format_Clean( &id->fmt );
    delete id;
}

int MediaReader::EsControl( es_out_t *out, int i_query, va_list args )
{
    MediaReader *self = get( out );

    switch( i_query )
    {
    case ES_OUT_GET_ES_STATE:
    {
        es_out_id_t *id = va_arg( args, es_out_id_t * );
        *va_arg( args, bool * ) = id == self->p_es;
        return VLC_SUCCESS;
    }
    case ES_OUT_SET_GROUP_PCR:
        (void) va_arg( args, int );
        /* fall through */
    case ES_OUT_SET_PCR:
    {
        vlc_tick_t i_pcr = va_arg( args, int64_t );
        if( self->firstPcr == VLC_TS_INVALID )
            self->firstPcr = i_pcr;
        return VLC_SUCCESS;
    }
    case ES_OUT_SET_ES_FMT:
    {
        es_out_id_t *id = va_arg( args, es_out_id_t * );
        const es_format_t *p_fmt = va_arg( args, const es_format_t * );
        if( id == NULL || p_fmt == NULL )
            return VLC_EGENERIC;
        if( id == self->p_es )
            self->deleteDecoders();
        es_format_Clean( &id->fmt );
        es_format_Copy( &id->fmt, p_fmt );
        id->fmt.i_codec = vlc_fourcc_GetCodec( p_fmt->i_cat, p_fmt->i_codec );
        return VLC_SUCCESS;
    }
    case ES_OUT_GET_EMPTY:
        *va_arg( args, bool * ) = true;
        return VLC_SUCCESS;
    case ES_OUT_POST_SUBNODE:
        input_item_node_Delete( va_arg( args, input_item_node_t * ) );
        return VLC_SUCCESS;
    case ES_OUT_GET_PCR_SYSTEM:
    case ES_OUT_MODIFY_PCR_SYSTEM:
        return VLC_EGENERIC;
    default:
        return i_query < ES_OUT_PRIVATE_START ? VLC_SUCCESS : VLC_EGENERIC;
    }
}

void MediaReader::dropBlocks()
{
    block_ChainRelease( p_blocks );
    p_blocks = NULL;
    pp_blocksLast = &p_blocks;
}

/*** Decoder ***/

int MediaReader::UpdateFormat( decoder_t *p_dec )
{
    video_format_t *p_fmt = &p_dec->fmt_out.video;

    /* Refuse opaque hardware surfaces */
    const vlc_chroma_description_t *p_desc =
        vlc_fourcc_GetChromaDescription( p_dec->fmt_out.i_codec );
    if( p_desc == NULL || p_desc->plane_count == 0
     || p_fmt->i_width == 0 || p_fmt->i_height == 0 )
        return -1;

    p_fmt->i_chroma = p_dec->fmt_out.i_codec;
    if( p_fmt->i_visible_width == 0 || p_fmt->i_visible_height == 0 )
    {
        p_fmt->i_visible_width = p_fmt->i_width;
        p_fmt->i_visible_height = p_fmt->i_height;
        p_fmt->i_x_offset = p_fmt->i_y_offset = 0;
    }
    return 0;
}

picture_t *MediaReader::NewPicture( decoder_t *p_dec )
{
    return picture_NewFromFormat( &p_dec->fmt_out.video );
}

int MediaReader::QueuePicture( decoder_t *p_dec, picture_t *p_pic )
{
    picture_fifo_Push( static_cast<picture_fifo_t *>( p_dec->p_queue_ctx ), p_pic );
    return 0;
}

decoder_t *MediaReader::createDecoder( const es_format_t *p_fmt, bool b_packetizer )
{
    decoder_t *p_dec = static_cast<decoder_t *>( vlc_object_create( p_obj, sizeof( *p_dec ) ) );
    if( p_dec == NULL )
        return NULL;

    es_format_Copy( &p_dec->fmt_in, p_fmt );
    es_format_Init( &p_dec->fmt_out, p_fmt->i_cat, 0 );
    p_dec->b_frame_drop_allowed = false;

    if( !b_packetizer )
    {
        p_dec->fmt_in.b_packetized = true;
        p_dec->pf_vout_format_update = UpdateFormat;
        p_dec->pf_vout_buffer_new = NewPicture;
        p_dec->pf_queue_video = QueuePicture;
        p_dec->p_queue_ctx = p_pictures;
    }

    p_dec->p_module = module_need( p_dec, b_packetizer ? "packetizer" : "video decoder",
                                   NULL, false );
    if( p_dec->p_module == NULL )
        deleteDecoder( p_dec );
    return p_dec;
}

void MediaReader::deleteDecoder( decoder_t *&p_dec )
{
    if( p_dec == NULL )
        return;
    if( p_dec->p_module != NULL )
        module_unneed( p_dec, p_dec->p_module );
    es_format_Clean( &p_dec->fmt_in );
    es_format_Clean( &p_dec->fmt_out );
    if( p_dec->p_description != NULL )
        vlc_meta_Delete( p_dec->p_description );
    vlc_object_release( p_dec );
    p_dec = NULL;
}

void MediaReader::deleteDecoders()
{
    deleteDecoder( p_decoder );
    deleteDecoder( p_packetizer );
}

/* A NULL block drains the decoder */
void MediaReader::decode( block_t *p_block )
{
    if( p_decoder == NULL )
    {
        if( p_block == NULL )
            return;
        p_decoder = createDecoder( p_packetizer ? &p_packetizer->fmt_out : &p_es->fmt, false );
        if( p_decoder == NULL )
        {
            block_Release( p_block );
            b_eof = true;
            return;
        }
    }

    if( p_block != NULL )
        /* The pictures before the seek point are wanted too */
        p_block->i_flags &= ~BLOCK_FLAG_PREROLL;

    int i_ret = p_decoder->pf_decode( p_decoder, p_block );
    if( i_ret != VLCDEC_SUCCESS )
    {
        if( i_ret == VLCDEC_RELOAD && p_block != NULL )
            block_Release( p_block );
        deleteDecoder( p_decoder );
        b_eof = true;
    }
}

/* A NULL block drains the packetizer and the decoder */
void MediaReader::packetize( block_t *p_block )
{
    if( p_block != NULL && p_packetizer == NULL && !p_es->fmt.b_packetized )
    {
        p_packetizer = createDecoder( &p_es->fmt, true );
        if( p_packetizer == NULL )
            p_es->fmt.b_packetized = true; /* let the decoder try */
    }

    if( p_packetizer == NULL )
    {
        decode( p_block );
        return;
    }

    block_t *p_input = p_block;
    block_t *p_output;
    while( !b_eof
        && ( p_output = p_packetizer->pf_packetize( p_packetizer,
                                                    p_block ? &p_input : NULL ) ) != NULL )
    {
        while( p_output != NULL )
        {
            block_t *p_next = p_output->p_next;
            p_output->p_next = NULL;
            if( b_eof )
                block_Release( p_output );
            else
                decode( p_output );
            p_output = p_next;
        }
    }
    if( p_block == NULL )
        decode( NULL );
    else if( b_eof && p_input != NULL )
        block_Release( p_input );
}

/* Demux once, and decode what comes out of it */
void MediaReader::demuxStep()
{
    int i_ret = demux_Demux( p_demux );

    block_t *p_block = p_blocks;
    p_blocks = NULL;
    pp_blocksLast = &p_blocks;

    while( p_block != NULL )
    {
        block_t *p_next = p_block->p_next;
        p_block->p_next = NULL;
        if( b_eof || p_es == NULL )
            block_Release( p_block );
        else
        {
            if( b_discontinuity )
            {
                p_block->i_flags |= BLOCK_FLAG_DISCONTINUITY;
                b_discontinuity = false;
            }
            packetize( p_block );
        }
        p_block = p_next;
    }

    if( i_ret != VLC_DEMUXER_SUCCESS && !b_eof )
    {
        packetize( NULL );
        b_eof = true;
    }
}

bool MediaReader::seek( vlc_tick_t time, float position )
{
    /* 'false' is for a fast seek, that is to a key frame */
    if( demux_Control( p_demux, DEMUX_SET_TIME, (int64_t)time, false ) != VLC_SUCCESS
     && demux_Control( p_demux, DEMUX_SET_POSITION, (double)position, false ) != VLC_SUCCESS )
        return false;

    dropBlocks();
    if( p_packetizer != NULL && p_packetizer->pf_flush != NULL )
        p_packetizer->pf_flush( p_packetizer );
    /* Flushing a decoder is only possible for its owner in the core (see
     * decoder_AbortPictures()), so start again with a new one */
    deleteDecoder( p_decoder );
    picture_t *p_pic;
    while( ( p_pic = picture_fifo_Pop( p_pictures ) ) != NULL )
        picture_Release( p_pic );

    b_discontinuity = true;
    b_eof = false;
    return true;
}

picture_t *MediaReader::nextPicture( vlc_tick_t deadline )
{
    for( ;; )
    {
        picture_t *p_pic = picture_fifo_Pop( p_pictures );
        if( p_pic != NULL )
            return p_pic;
        if( b_eof || aborted() || mdate() > deadline )
            return NULL;
        demuxStep();
    }
}

/*** Conversion ***/

QImage MediaReader::convert( picture_t *p_pic, const QSize &box )
{
    video_format_t fmt_in = p_pic->format;
    if( fmt_in.i_sar_num == 0 || fmt_in.i_sar_den == 0 )
        fmt_in.i_sar_num = fmt_in.i_sar_den = 1;

    /* The rotation is applied after the scaling */
    const bool b_swap = ORIENT_IS_SWAP( fmt_in.orientation );
    QSizeF size( (qreal)fmt_in.i_visible_width * fmt_in.i_sar_num / fmt_in.i_sar_den,
                 fmt_in.i_visible_height );
    size.scale( b_swap ? box.transposed() : box, Qt::KeepAspectRatio );

    video_format_t fmt_out;
    video_format_Init( &fmt_out, VLC_CODEC_RGB32 );
    fmt_out.i_width = fmt_out.i_visible_width = qMax( 16, qRound( size.width() ) & ~1 );
    fmt_out.i_height = fmt_out.i_visible_height = qMax( 16, qRound( size.height() ) & ~1 );
    fmt_out.i_sar_num = fmt_out.i_sar_den = 1;
    fmt_out.orientation = fmt_in.orientation;

    picture_t *p_rgb = image_Convert( p_image, p_pic, &fmt_in, &fmt_out );
    if( p_rgb == NULL )
        return QImage();

    QImage image = QImage( p_rgb->p[0].p_pixels, fmt_out.i_visible_width,
                           fmt_out.i_visible_height, p_rgb->p[0].i_pitch,
                           QImage::Format_RGB32 ).copy();
    picture_Release( p_rgb );

    switch( fmt_in.orientation )
    {
        case ORIENT_TOP_RIGHT:    return image.mirrored( true, false );
        case ORIENT_BOTTOM_LEFT:  return image.mirrored( false, true );
        case ORIENT_BOTTOM_RIGHT: return image.mirrored( true, true );
        case ORIENT_LEFT_TOP:     return image.transformed( QTransform( 0, 1, 1, 0, 0, 0 ) );
        case ORIENT_LEFT_BOTTOM:  return image.transformed( QTransform( 0, -1, 1, 0, 0, 0 ) );
        case ORIENT_RIGHT_TOP:    return image.transformed( QTransform( 0, 1, -1, 0, 0, 0 ) );
        case ORIENT_RIGHT_BOTTOM: return image.transformed( QTransform( 0, -1, -1, 0, 0, 0 ) );
        default:                  return image;
    }
}

/*****************************************************************************
 * ThumbnailWorker
 *****************************************************************************/
ThumbnailWorker::ThumbnailWorker( intf_thread_t *_p_intf, QObject *parent )
    : QThread( parent ), p_intf( _p_intf ), b_pending( false ),
      b_superseded( false ), b_close( false ), b_quit( false )
{
}

ThumbnailWorker::~ThumbnailWorker()
{
    lock.lock();
    b_quit = true;
    wait_cond.wakeAll();
    lock.unlock();
    wait();
}

void ThumbnailWorker::request( const Request &req )
{
    QMutexLocker locker( &lock );
    pending = req;
    b_pending = true;
    b_superseded = true;
    wait_cond.wakeAll();
}

void ThumbnailWorker::cancel()
{
    QMutexLocker locker( &lock );
    b_pending = false;
    b_superseded = true;
}

void ThumbnailWorker::close()
{
    QMutexLocker locker( &lock );
    b_pending = false;
    b_superseded = true;
    b_close = true;
    wait_cond.wakeAll();
}

bool ThumbnailWorker::isSuperseded()
{
    QMutexLocker locker( &lock );
    return b_superseded || b_quit;
}

void ThumbnailWorker::run()
{
    MediaReader reader( p_intf, [this]() {
        QMutexLocker locker( &lock );
        return b_close || b_quit;
    } );

    QMutexLocker locker( &lock );
    while( !b_quit )
    {
        if( b_close )
        {
            b_close = false;
            locker.unlock();
            reader.close();
            locker.relock();
        }
        else if( b_pending )
        {
            Request req = pending;
            b_pending = false;
            b_superseded = false;
            locker.unlock();
            process( reader, req );
            locker.relock();
        }
        else if( !wait_cond.wait( &lock, reader.b_opened ? IDLE_TIMEOUT : ULONG_MAX ) )
            b_close = true;
    }
}

void ThumbnailWorker::process( MediaReader &reader, const Request &req )
{
    /* A media that cannot be opened is not tried again */
    if( reader.uri != req.uri && !reader.open( req.uri ) )
        return;
    if( !reader.b_opened )
        return;

    /* Formats without an index (like TS) may seek between two key frames, and
     * then only the second one can be decoded. Try again from further back. */
    picture_t *p_pic = NULL;
    foreach( vlc_tick_t back, QList<vlc_tick_t>() << 0 << 4 * CLOCK_FREQ << 15 * CLOCK_FREQ )
    {
        const vlc_tick_t time = qMax<vlc_tick_t>( req.time - back, 0 );
        if( !reader.seek( time, req.time > 0 ? req.position * time / req.time : 0.f ) )
            break;

        /* Always get the first picture, even when there is a newer request, so
         * that there is something to show while the mouse is moving */
        picture_t *p_first = reader.nextPicture( mdate() + PICTURE_TIMEOUT );
        if( p_first != NULL )
        {
            if( p_pic != NULL )
                picture_Release( p_pic );
            p_pic = p_first;
            if( reader.streamTime( p_pic ) <= req.time + LATE_TOLERANCE )
                break;
        }
        if( time == 0 || isSuperseded() )
            break;
    }
    if( p_pic == NULL )
        return;

    const bool b_exact = reader.streamTime( p_pic ) >= req.time;
    QImage image = reader.convert( p_pic, req.size );
    if( !image.isNull() )
        emit done( req.media, req.key, image, b_exact && !isSuperseded() );

    /* This was a key frame. Continue up to the requested time. */
    if( !b_exact )
    {
        vlc_tick_t deadline = mdate() + REFINE_TIMEOUT;
        while( !isSuperseded() && reader.streamTime( p_pic ) < req.time )
        {
            picture_t *p_next = reader.nextPicture( deadline );
            if( p_next == NULL )
                break;
            picture_Release( p_pic );
            p_pic = p_next;
        }
        if( !isSuperseded() )
        {
            image = reader.convert( p_pic, req.size );
            if( !image.isNull() )
                emit done( req.media, req.key, image, true );
        }
    }
    picture_Release( p_pic );
}

/*****************************************************************************
 * VideoThumbnailer
 *****************************************************************************/
VideoThumbnailer::VideoThumbnailer( intf_thread_t *_p_intf, QObject *parent )
    : QObject( parent ), p_intf( _p_intf ), worker( NULL ), cache( CACHE_SIZE ), media( 0 )
{
}

VideoThumbnailer::~VideoThumbnailer()
{
    delete worker;
}

void VideoThumbnailer::reset()
{
    media++;
    uri.clear();
    cache.clear();
    if( worker != NULL )
        worker->close();
}

void VideoThumbnailer::cancel()
{
    if( worker != NULL )
        worker->cancel();
}

qint64 VideoThumbnailer::request( float position, int length, const QSize &_size,
                                 qint64 currentKey, QImage *image )
{
    input_thread_t *p_input = THEMIM->getInput();
    if( p_input == NULL || length <= 0 || var_CountChoices( p_input, "video-es" ) <= 0 )
        return -1;

    if( uri.isEmpty() )
    {
        char *psz_uri = input_item_GetURI( input_GetItem( p_input ) );
        uri = psz_uri;
        free( psz_uri );
    }
    /* Do not open more connections to remote servers */
    if( !uri.startsWith( "file://" ) )
        return -1;

    if( size != _size )
    {
        size = _size;
        cache.clear();
    }

    /* Nearby positions share the same picture */
    const vlc_tick_t step = qBound( CLOCK_FREQ / 4, length * CLOCK_FREQ / 500, 5 * CLOCK_FREQ );
    const vlc_tick_t time = position * (double)length * CLOCK_FREQ;
    const qint64 key = time / step;

    if( key == currentKey )
        return key;

    if( const QImage *cached = cache.object( key ) )
    {
        *image = *cached;
        cancel();
        return key;
    }

    if( worker == NULL )
    {
        worker = new ThumbnailWorker( p_intf, this );
        connect( worker, &ThumbnailWorker::done, this, &VideoThumbnailer::workerDone );
        worker->start( QThread::LowPriority );
    }

    ThumbnailWorker::Request req;
    req.uri = uri;
    req.media = media;
    req.key = key;
    req.time = key * step;
    req.position = (double)req.time / CLOCK_FREQ / length;
    req.size = size;
    worker->request( req );
    return key;
}

void VideoThumbnailer::workerDone( int _media, qint64 key, const QImage &image, bool b_final )
{
    if( _media != media )
        return;
    if( b_final )
        cache.insert( key, new QImage( image ),
                      qMax( 1, image.bytesPerLine() * image.height() / 1024 ) );
    emit ready( key, image );
}

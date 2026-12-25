/*****************************************************************************
 * thumbnailer.hpp : video thumbnails for the seek slider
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

#ifndef VLC_QT_THUMBNAILER_HPP_
#define VLC_QT_THUMBNAILER_HPP_

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "qt.hpp"

#include <QObject>
#include <QByteArray>
#include <QCache>
#include <QImage>
#include <QMutex>
#include <QSize>
#include <QWaitCondition>

/* vlc_threads.h defines msleep() as a macro, but it is a method of QThread */
#pragma push_macro("msleep")
#undef msleep
#include <QThread>
#pragma pop_macro("msleep")

/**
 * Thread that opens its own copy of the current file, and decodes single
 * pictures from it. The playback is not involved at all.
 */
class ThumbnailWorker : public QThread
{
    Q_OBJECT
public:
    struct Request
    {
        QByteArray uri;
        int media;       /* identifies the media the request is for */
        qint64 key;      /* identifies the picture within the media */
        vlc_tick_t time;
        float position;
        QSize size;      /* bounding box of the thumbnail, in pixels */
    };

    ThumbnailWorker( intf_thread_t *, QObject *parent );
    virtual ~ThumbnailWorker();

    void request( const Request & ); /* replaces any pending request */
    void cancel();                   /* forget the pending request */
    void close();                    /* forget the media */

signals:
    /* May be emitted twice for a request: with the closest key frame at first,
     * and then with the exact picture (b_final) */
    void done( int media, qint64 key, const QImage &image, bool b_final );

protected:
    void run() Q_DECL_OVERRIDE;

private:
    void process( class MediaReader &, const Request & );
    bool isSuperseded();

    intf_thread_t *p_intf;
    QMutex lock;
    QWaitCondition wait_cond;
    Request pending;
    bool b_pending;
    bool b_superseded; /* the request being processed is not wanted anymore */
    bool b_close;
    bool b_quit;
};

/** Front-end of the worker, for the interface thread. */
class VideoThumbnailer : public QObject
{
    Q_OBJECT
public:
    VideoThumbnailer( intf_thread_t *, QObject *parent );
    virtual ~VideoThumbnailer();

    /**
     * Ask for the thumbnail of the current input at the given position.
     * \param length duration of the input in seconds
     * \param currentKey the key already requested. If it is still the right one,
     *                   nothing is done. -1 if none.
     * \param image set to the thumbnail if it is immediately available.
     *              Otherwise ready() will be emitted later.
     * \return the key of the thumbnail, -1 if there cannot be any.
     */
    qint64 request( float position, int length, const QSize &size,
                    qint64 currentKey, QImage *image );
    void cancel();

public slots:
    void reset(); /* the input changed */

signals:
    void ready( qint64 key, const QImage &image );

private slots:
    void workerDone( int media, qint64 key, const QImage &image, bool b_final );

private:
    intf_thread_t *p_intf;
    ThumbnailWorker *worker; /* created on first use */
    QCache<qint64, QImage> cache;
    QByteArray uri;
    QSize size;
    int media;
};

#endif

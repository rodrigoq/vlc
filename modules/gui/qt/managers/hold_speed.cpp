/*****************************************************************************
 * hold_speed.cpp : play faster while the left mouse button is held on the video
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

#include "managers/hold_speed.hpp"
#include "input_manager.hpp"

#include <vlc_vout_osd.h>

#include <QTimer>

namespace {
    /* How long the button must be held before speeding up. Shorter presses
     * are regular clicks (or the first half of a double click). */
    int const HOLD_DELAY = 300; /* ms */
    float const HOLD_RATE = 2.f;
}

HoldSpeedController::HoldSpeedController( intf_thread_t *_p_intf, QObject *parent )
    : QObject( parent ), p_intf( _p_intf ), b_holding( false ), f_savedRate( 1.f )
{
    holdTimer = new QTimer( this );
    holdTimer->setSingleShot( true );
    holdTimer->setInterval( HOLD_DELAY );
    connect( holdTimer, &QTimer::timeout, this, &HoldSpeedController::startHold );
}

HoldSpeedController::~HoldSpeedController()
{
    setVouts( NULL, 0 );
}

/* The mouse events of the video do not go through Qt on every platform (on
 * Windows the video output has its own window and thread), so listen to the
 * video outputs instead. */
void HoldSpeedController::setVouts( vout_thread_t **pp_vout, int i_vout )
{
    QVector<vout_thread_t *> newVouts;
    for( int i = 0; i < i_vout; i++ )
        newVouts.append( pp_vout[i] );

    if( newVouts == vouts )
        return;

    /* The release event of a removed video output would never be received */
    stopHold();

    foreach( vout_thread_t *p_vout, vouts )
    {
        var_DelCallback( p_vout, "mouse-button-down", MouseButtonCallback, this );
        vlc_object_release( p_vout );
    }

    vouts = newVouts;
    foreach( vout_thread_t *p_vout, vouts )
    {
        vlc_object_hold( p_vout );
        var_AddCallback( p_vout, "mouse-button-down", MouseButtonCallback, this );
    }
}

/* Called from the video output thread */
int HoldSpeedController::MouseButtonCallback( vlc_object_t *, const char *,
                                              vlc_value_t oldval, vlc_value_t newval,
                                              void *data )
{
    HoldSpeedController *self = static_cast<HoldSpeedController *>( data );
    bool b_down = newval.i_int & 1; /* left button */

    if( b_down != bool( oldval.i_int & 1 ) )
        QMetaObject::invokeMethod( self, "buttonChanged", Qt::QueuedConnection,
                                   Q_ARG( bool, b_down ) );
    return VLC_SUCCESS;
}

void HoldSpeedController::buttonChanged( bool b_down )
{
    stopHold();
    if( b_down && !vouts.isEmpty() )
        holdTimer->start();
}

void HoldSpeedController::startHold()
{
    input_thread_t *p_input = THEMIM->getInput();
    if( p_input == NULL
     || var_GetInteger( p_input, "state" ) != PLAYING_S
     || !var_GetBool( p_input, "can-rate" ) )
        return;

    /* Dragging moves the point of view of 360° videos */
    foreach( vout_thread_t *p_vout, vouts )
        if( var_GetBool( p_vout, "viewpoint-changeable" ) )
            return;

    f_savedRate = var_GetFloat( p_input, "rate" );
    b_holding = true;
    var_SetFloat( THEPL, "rate", HOLD_RATE );
    showRate( HOLD_RATE );
}

void HoldSpeedController::stopHold()
{
    holdTimer->stop();
    if( !b_holding )
        return;

    b_holding = false;
    var_SetFloat( THEPL, "rate", f_savedRate );
    showRate( f_savedRate );
}

void HoldSpeedController::showRate( float f_rate )
{
    foreach( vout_thread_t *p_vout, vouts )
        vout_OSDMessage( p_vout, VOUT_SPU_CHANNEL_OSD, "%.2fx", f_rate );
}

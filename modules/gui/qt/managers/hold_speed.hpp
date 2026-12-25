/*****************************************************************************
 * hold_speed.hpp : play faster while the left mouse button is held on the video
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

#ifndef VLC_QT_HOLD_SPEED_HPP_
#define VLC_QT_HOLD_SPEED_HPP_

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "qt.hpp"

#include <vlc_vout.h>

#include <QObject>
#include <QVector>

class QTimer;

class HoldSpeedController : public QObject
{
    Q_OBJECT
public:
    HoldSpeedController( intf_thread_t *, QObject *parent );
    virtual ~HoldSpeedController();

public slots:
    void setVouts( vout_thread_t **pp_vout, int i_vout );

private slots:
    void buttonChanged( bool b_down );
    void startHold();

private:
    static int MouseButtonCallback( vlc_object_t *, const char *,
                                    vlc_value_t, vlc_value_t, void * );
    void stopHold();
    void showRate( float f_rate );

    intf_thread_t *p_intf;
    QVector<vout_thread_t *> vouts; /* held */
    QTimer *holdTimer;
    bool b_holding;
    float f_savedRate;
};

#endif

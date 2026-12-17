#!/bin/sh
# PanoBSD default XDM user session
xsetroot -solid "#203848"
twm &
xclock -digital -geometry -0+0 &
exec xterm

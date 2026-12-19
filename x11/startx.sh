#!/bin/sh
if [ -z "$XAUTHORITY" ]; then
	XAUTHORITY="${HOME:-/}/.Xauthority"
	export XAUTHORITY
fi
if [ -x /usr/X11R6/bin/xauth ]; then
	/usr/X11R6/bin/xauth generate :0 MIT-MAGIC-COOKIE-1 >/dev/null 2>&1
fi
exec /usr/X11R6/bin/xinit "$@"

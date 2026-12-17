#!/bin/sh
#
# PROVIDE: inetd
# REQUIRE: network syslogd
# KEYWORD: shutdown

$_rc_subr_loaded . /etc/rc.subr

name="inetd"
rcvar="inetd"
command="/usr/sbin/inetd"
pidfile="/var/run/inetd.pid"

load_rc_config $name
run_rc_command "$1"

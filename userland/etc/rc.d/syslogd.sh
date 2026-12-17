#!/bin/sh
#
# PROVIDE: syslogd
# REQUIRE: mountcritlocal network
# KEYWORD: shutdown

$_rc_subr_loaded . /etc/rc.subr

name="syslogd"
rcvar="syslogd"
command="/usr/sbin/syslogd"
pidfile="/var/run/syslog.pid"

load_rc_config $name
run_rc_command "$1"

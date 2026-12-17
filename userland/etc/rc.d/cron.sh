#!/bin/sh
#
# PROVIDE: cron
# REQUIRE: mountall syslogd
# KEYWORD: shutdown

$_rc_subr_loaded . /etc/rc.subr

name="cron"
rcvar="cron"
command="/usr/sbin/cron"
pidfile="/var/run/cron.pid"

load_rc_config $name
run_rc_command "$1"

#!/bin/sh
#
# PROVIDE: local
# REQUIRE: mountall network dhclient syslogd inetd telnetd cron xfs
# KEYWORD: shutdown

$_rc_subr_loaded . /etc/rc.subr

name="local"
rcvar="local"
start_cmd="local_start"
stop_cmd="local_stop"

local_start()
{
	if [ -r /etc/rc.local ]; then
		. /etc/rc.local
	fi
	return 0
}

local_stop()
{
	if [ -r /etc/rc.shutdown.local ]; then
		. /etc/rc.shutdown.local
	fi
	return 0
}

load_rc_config $name
run_rc_command "$1"

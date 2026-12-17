#!/bin/sh
#
# PROVIDE: mixer
# REQUIRE: mountcritlocal

$_rc_subr_loaded . /etc/rc.subr

name="mixer"
rcvar="mixer"
start_cmd="mixer_start"
stop_cmd=":"

mixer_start()
{
	[ -x /usr/bin/mixer ] || return 0
	case "$mixer_flags" in
	"") return 0 ;;
	*) /usr/bin/mixer $mixer_flags ;;
	esac
}

load_rc_config $name
run_rc_command "$1"

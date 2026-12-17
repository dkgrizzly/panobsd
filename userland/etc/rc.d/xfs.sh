#!/bin/sh
#
# PROVIDE: xfs
# REQUIRE: mountall network
# KEYWORD: shutdown

$_rc_subr_loaded . /etc/rc.subr

name="xfs"
rcvar="xfs"
command="/usr/X11R6/bin/xfs"
pidfile="/var/run/xfs.pid"
start_cmd="xfs_start"

xfs_start()
{
	local _rc_pid
	[ -x "$command" ] || return 0
	_rc_pid=`check_pidfile "$pidfile" "$command"`
	case "$_rc_pid" in
	"") ;;
	*)
		warn "$name already running? (pid=$_rc_pid)."
		return 0
		;;
	esac
	info "Starting $name."
	"$command" $xfs_flags &
	echo $! > "$pidfile"
	return 0
}

load_rc_config $name
run_rc_command "$1"

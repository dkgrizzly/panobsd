#!/bin/sh
#
# PROVIDE: telnetd
# REQUIRE: network dhclient
# KEYWORD: shutdown

$_rc_subr_loaded . /etc/rc.subr

name="telnetd"
rcvar="telnetd"
command="/usr/libexec/telnetd"
pidfile="/var/run/telnetd.pid"
start_cmd="telnetd_start"

telnetd_start()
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
	"$command" $telnetd_flags &
	echo $! > "$pidfile"
	return 0
}

load_rc_config $name
if ! checkyesno "$rcvar" 2>/dev/null; then
	case "${_rc_bootargs_loaded:-}" in
	"")
		if [ -x /usr/bin/bootargs ]; then
			_rc_bootargs=`/usr/bin/bootargs`
		else
			_rc_bootargs=""
		fi
		_rc_bootargs_loaded=YES
		;;
	esac
	case " $_rc_bootargs " in
	*" telnetd=1 "*) telnetd=YES ;;
	esac
fi
run_rc_command "$1"

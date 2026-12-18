#!/bin/sh
#
# PROVIDE: dhclient
# REQUIRE: network
# KEYWORD: shutdown

$_rc_subr_loaded . /etc/rc.subr

name="dhclient"
rcvar="dhclient"
start_cmd="dhclient_start"
stop_cmd=":"

dhclient_start()
{
	if is_nfs_root; then
		return 0
	fi
	[ -x /sbin/dhclient ] || return 0
	/sbin/dhclient ${dhclient_flags:-pano0}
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
	*" dhcp=1 "*) dhclient=YES ;;
	esac
fi
run_rc_command "$1"

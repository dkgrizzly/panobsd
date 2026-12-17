#!/bin/sh
#
# PROVIDE: swap1
# REQUIRE: root

$_rc_subr_loaded . /etc/rc.subr

name="swap1"
rcvar="swap_enable"
start_cmd="swap1_start"
stop_cmd=":"

swap1_start()
{
	local _dev _mp _vfstype _rest
	[ -r /etc/fstab ] || return 0
	[ -x /sbin/swapon ] || return 0
	while read _dev _mp _vfstype _rest; do
		case "$_dev" in
		""|\#*) continue ;;
		esac
		if [ "$_vfstype" = "swap" ]; then
			/sbin/swapon -a
			return 0
		fi
	done < /etc/fstab
	return 0
}

load_rc_config $name
run_rc_command "$1"

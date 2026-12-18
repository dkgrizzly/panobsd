#!/bin/sh
#
# PROVIDE: network
# REQUIRE: mountcritlocal

$_rc_subr_loaded . /etc/rc.subr

name="network"
start_cmd="network_start"
stop_cmd=":"

network_start()
{
	local _if _args

	if [ -n "$hostname" ] && [ -x /bin/hostname ]; then
		/bin/hostname "$hostname"
	fi

	for _if in $network_interfaces; do
		if is_nfs_root && [ "$_if" = "pano0" ]; then
			continue
		fi
		eval "_args=\"\$ifconfig_${_if}\""
		if [ -n "$_args" ]; then
			/sbin/ifconfig "$_if" $_args
		fi
	done

	if ! is_nfs_root && [ -n "$defaultroute" ] && [ -x /sbin/route ]; then
		/sbin/route add default "$defaultroute"
	fi
	return 0
}

load_rc_config $name
run_rc_command "$1"

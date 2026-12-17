#!/bin/sh
#
# PROVIDE: mountall
# REQUIRE: mountcritlocal swap1

$_rc_subr_loaded . /etc/rc.subr

name="mountall"
start_cmd="mountall_start"
stop_cmd=":"

mountall_start()
{
	if fstab_has_entries; then
		/sbin/mount -a
	fi
	return 0
}

load_rc_config $name
run_rc_command "$1"

#!/bin/sh
#
# PROVIDE: root
# REQUIRE: fsck

$_rc_subr_loaded . /etc/rc.subr

name="root"
start_cmd="root_start"
stop_cmd=":"

root_start()
{
	if is_nfs_root; then
		return 0
	fi
	/sbin/mount -u -w /
}

load_rc_config $name
run_rc_command "$1"

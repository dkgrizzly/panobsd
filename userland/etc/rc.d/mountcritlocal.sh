#!/bin/sh
#
# PROVIDE: mountcritlocal
# REQUIRE: root

$_rc_subr_loaded . /etc/rc.subr

name="mountcritlocal"
start_cmd="mountcritlocal_start"
stop_cmd=":"

mountcritlocal_start()
{
	local _fs
	if is_nfs_root; then
		return 0
	fi
	for _fs in $critical_filesystems_local; do
		if fstab_has_mount "$_fs"; then
			/sbin/mount "$_fs"
		fi
	done
	return 0
}

load_rc_config $name
run_rc_command "$1"

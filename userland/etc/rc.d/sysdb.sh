#!/bin/sh
#
# PROVIDE: sysdb
# REQUIRE: mountcritlocal

$_rc_subr_loaded . /etc/rc.subr

name="sysdb"
start_cmd="sysdb_start"
stop_cmd=":"

sysdb_start()
{
	if [ ! -c /dev/ptypf ] && [ -x /dev/MAKEDEV ]; then
		/bin/sh /dev/MAKEDEV /dev >/dev/null 2>&1 || true
	fi
	if [ -d /var/run ]; then
		/bin/cp /dev/null /var/run/utmp
	fi
	if [ -d /var/log ] && [ ! -f /var/log/wtmp ]; then
		/bin/cp /dev/null /var/log/wtmp
	fi
	if [ -x /usr/sbin/dev_mkdb ]; then
		/usr/sbin/dev_mkdb
	fi
	return 0
}

load_rc_config $name
run_rc_command "$1"

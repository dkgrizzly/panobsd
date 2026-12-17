#!/bin/sh
#
# PROVIDE: cleartmp
# REQUIRE: mountall

$_rc_subr_loaded . /etc/rc.subr

name="cleartmp"
rcvar="clear_tmp"
start_cmd="cleartmp_start"
stop_cmd=":"

cleartmp_start()
{
	local _entry
	[ -d /tmp ] || return 0
	for _entry in /tmp/*; do
		[ -f "$_entry" ] || [ -d "$_entry" ] && /bin/rm -rf "$_entry"
	done
	return 0
}

load_rc_config $name
run_rc_command "$1"

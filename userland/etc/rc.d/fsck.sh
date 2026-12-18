#!/bin/sh
#
# PROVIDE: fsck
# BEFORE: root

$_rc_subr_loaded . /etc/rc.subr

name="fsck"
start_cmd="fsck_start"
stop_cmd=":"

fsck_pass()
{
	local _want_pass _dev _mp _vfstype _opts _freq _pass _rest
	_want_pass="$1"
	while read _dev _mp _vfstype _opts _freq _pass _rest; do
		case "$_dev" in
		""|\#*) continue ;;
		esac
		case "$_vfstype" in
		ufs|ffs) ;;
		*) continue ;;
		esac
		case "${_pass:-0}" in
		1) [ "$_want_pass" = "1" ] || continue ;;
		0) continue ;;
		*) [ "$_want_pass" = "2" ] || continue ;;
		esac
		/sbin/fsck_ffs ${fsck_flags:--p} "$_dev"
	done < /etc/fstab
}

fsck_start()
{
	local _rootdev _tok

	if is_nfs_root; then
		return 0
	fi

	if fstab_has_entries; then
		fsck_pass 1
		fsck_pass 2
		return 0
	fi

	_rootdev=""
	for _tok in `/sbin/mount`; do
		_rootdev="$_tok"
		break
	done
	case "$_rootdev" in
	/dev/sd0a) /sbin/fsck_ffs ${fsck_flags:--p} /dev/rsd0a ;;
	/dev/sd0b) /sbin/fsck_ffs ${fsck_flags:--p} /dev/rsd0b ;;
	/dev/sd0c) /sbin/fsck_ffs ${fsck_flags:--p} /dev/rsd0c ;;
	/dev/sd0d) /sbin/fsck_ffs ${fsck_flags:--p} /dev/rsd0d ;;
	/dev/sd0)  /sbin/fsck_ffs ${fsck_flags:--p} /dev/rsd0 ;;
	esac
	return 0
}

load_rc_config $name
run_rc_command "$1"

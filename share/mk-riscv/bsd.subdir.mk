# PanoBSD RV32 bsd.subdir.mk

.MAIN: all

BINGRP?=	bin
BINOWN?=	bin
BINMODE?=	555

_SUBDIRUSE: .USE
	@for entry in ${SUBDIR}; do \
		if test -d ${.CURDIR}/$${entry}.${MACHINE}; then \
			echo "===> $${entry}.${MACHINE}"; \
			(cd ${.CURDIR}/$${entry}.${MACHINE} && ${MAKE} ${.TARGET:S/realinstall/install/}); \
		else \
			echo "===> $$entry"; \
			(cd ${.CURDIR}/$${entry} && ${MAKE} ${.TARGET:S/realinstall/install/}); \
		fi; \
	done

${SUBDIR}::
	@if test -d ${.TARGET}.${MACHINE}; then \
		(cd ${.CURDIR}/${.TARGET}.${MACHINE} && ${MAKE} all); \
	else \
		(cd ${.CURDIR}/${.TARGET} && ${MAKE} all); \
	fi

.if !target(all)
all: _SUBDIRUSE
.endif

.if !target(clean)
clean: _SUBDIRUSE
.endif

.if !target(cleandir)
cleandir: _SUBDIRUSE
.endif

.if !target(depend)
depend: _SUBDIRUSE
.endif

.if !target(manpages)
manpages: _SUBDIRUSE
.endif

.if !target(install)
.if !target(beforeinstall)
beforeinstall:
.endif
.if !target(afterinstall)
afterinstall:
.endif
install: afterinstall
afterinstall: realinstall
realinstall: beforeinstall _SUBDIRUSE
.endif
.if !target(maninstall)
maninstall: _SUBDIRUSE
.endif

.if !target(lint)
lint: _SUBDIRUSE
.endif

.if !target(obj)
obj: _SUBDIRUSE
.endif

.if !target(objdir)
objdir: _SUBDIRUSE
.endif

.if !target(tags)
tags: _SUBDIRUSE
.endif

.if !target(package)
package: _SUBDIRUSE
.endif

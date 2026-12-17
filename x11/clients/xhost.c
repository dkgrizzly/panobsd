/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */

#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <X11/Xlib.h>
#include <X11/Xauth.h>

int main(int argc, char **argv)
{
	Display *dpy = XOpenDisplay(NULL);
	int i;

	if (!dpy) {
		fprintf(stderr, "xhost: unable to open display\n");
		return 1;
	}
	if (argc <= 1) {
		int nh = 0;
		Bool enabled = True;
		XHostAddress *hosts = XListHosts(dpy, &nh, &enabled);
		printf("access control %s, only authorized clients can connect\n",
		    enabled ? "enabled" : "disabled");
		for (i = 0; i < nh; i++) {
			if (hosts[i].family == FamilyInternet && hosts[i].length == 4) {
				struct in_addr ina;
				memcpy(&ina.s_addr, hosts[i].address, 4);
				printf("INET:%s\n", inet_ntoa(ina));
			} else {
				printf("FAM(%d)\n", hosts[i].family);
			}
		}
		XFree(hosts);
		XCloseDisplay(dpy);
		return 0;
	}

	for (i = 1; i < argc; i++) {
		const char *arg = argv[i];
		if (strcmp(arg, "+") == 0) {
			XDisableAccessControl(dpy);
		} else if (strcmp(arg, "-") == 0) {
			XEnableAccessControl(dpy);
		} else if (arg[0] == '+' || arg[0] == '-') {
			int add = (arg[0] == '+');
			const char *name = arg + 1;
			struct in_addr ina;
			XHostAddress ha;
			if (strncmp(name, "local:", 6) == 0) {
				ha.family = FamilyLocal;
				ha.length = 0;
				ha.address = NULL;
			} else {
				if (inet_aton(name, &ina) == 0) {
					struct hostent *he = gethostbyname(name);
					if (!he || !he->h_addr_list || !he->h_addr_list[0]) {
						fprintf(stderr, "xhost: unknown host '%s'\n", name);
						continue;
					}
					memcpy(&ina.s_addr, he->h_addr_list[0], 4);
				}
				ha.family = FamilyInternet;
				ha.length = 4;
				ha.address = (char *)&ina.s_addr;
			}
			if (add) XAddHost(dpy, &ha);
			else XRemoveHost(dpy, &ha);
		}
	}
	XSync(dpy, False);
	XCloseDisplay(dpy);
	return 0;
}

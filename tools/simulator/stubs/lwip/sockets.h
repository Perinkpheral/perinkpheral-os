/* SPDX-License-Identifier: MIT */
#pragma once
/* The device's TCP exchange (poller_tcp.c) runs in the simulator on the computer's sockets. */
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

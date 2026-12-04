/* SPDX-License-Identifier: MIT */
#pragma once
/* The TCP exchange runs here against the computer's own sockets, on the loopback only. */
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

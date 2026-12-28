// windowsloader - runs Windows arcade games with emulated cabinet hardware
// Copyright (C) 2026 Benjamin Maurin - njz3
// License: GNU General Public License version 3 (GPL v3)

#pragma once

// LINK = AUTO for a game whose cabinet number must be known before its programs start (Initial D 6, 7,
// 8, Zero and THE ARCADE: the seat is in their backup or in amdaemon's DIP switches, the shop's server
// box on cabinet 1): the PCs starting the same game look for each other here, on the network. game: the
// game's short name; wait: ms from this PC's start, the first to get there ending the search for all
// those found; net: the start of the card's address to use, or empty; wish: this PC's preferred place
// (CABINET), 0 none. list gets LINK's addresses, cabinet 1 first; say: the launcher's messages. Returns
// the cabinets' count and this one's number in *cabinet; 0 none found, or none that agrees: the cabinet
// alone
int wl_autolink(const char *game, int wait, const char *net, int wish, char *list, size_t size, int *cabinet,
                void (*say)(const char *fmt, ...));

// windowsloader - runs Windows arcade games with emulated cabinet hardware
// Copyright (C) 2026 Benjamin Maurin - njz3
// License: GNU General Public License version 3 (GPL v3)
//
// This program is free software: you can redistribute it and/or modify it under the terms of
// the GNU General Public License version 3 as published by the Free Software Foundation.
// It is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even
// the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the LICENSE
// file for the full text. The author reserves the right to change the license of this code.

// LINK = AUTO before the game starts (autolink.h). The other games' search is the DLL's (link.cpp): a
// cabinet found while they run is added; here the numbers are set once, the same on every PC.
//
// Each PC says "WLSEAT1 <game> <its tag> <its wish> <ms since its start>" four times a second on
// UDP SEARCH_PORT. The search ends `wait` ms after the FIRST PC's start, so at the same moment on
// all of them, or 1.5 s after the fourth is found. A PC started in the last 1.5 s is not in the
// group, by the same rule on both sides: it goes on looking for others. The numbers: the wishes'
// order, then the addresses'.

#define _WINSOCK_DEPRECATED_NO_WARNINGS
#include <winsock2.h>
#include <windows.h>
#include <iphlpapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "autolink.h"

#define SEARCH_PORT 50768
#define CABINETS 4 // two pairs of seats, all these games have
#define PEERS 32
#define LATE 1500 // ms: the last PC taken has the time to hear the others

struct Cabinet
{
    ULONG ip;
    unsigned tag;
    int wish;
    DWORD start, seen; // this PC's clock
    int me;
};

// The network card: an Ethernet or Wi-Fi one, with a gateway and a private address rather; VPNs and
// virtual cards left out (link.cpp's auto_card)
static int network_card(const char *net, ULONG *mine, ULONG *mask)
{
    static const char *const virt[] = {"vpn", "teamviewer", "virtual", "hyper-v", "vmware", "virtualbox", "tap-", "tap ", "tailscale",
                                       "zerotier", "radmin", "hamachi", "wireguard", "loopback", "bluetooth", "wintun", "npcap"};
    ULONG size = 0;
    if (GetAdaptersInfo(NULL, &size) != ERROR_BUFFER_OVERFLOW)
        return 0;
    IP_ADAPTER_INFO *cards = (IP_ADAPTER_INFO *)malloc(size);
    int best = 0;
    if (cards && GetAdaptersInfo(cards, &size) == NO_ERROR)
        for (IP_ADAPTER_INFO *a = cards; a; a = a->Next)
        {
            char desc[sizeof a->Description];
            strncpy_s(desc, a->Description, _TRUNCATE);
            _strlwr_s(desc);
            int skip = a->Type != MIB_IF_TYPE_ETHERNET && a->Type != IF_TYPE_IEEE80211;
            for (size_t v = 0; v < sizeof virt / sizeof *virt && !skip; v++)
                skip = strstr(desc, virt[v]) != NULL;
            for (IP_ADDR_STRING *ip = &a->IpAddressList; ip && !skip; ip = ip->Next)
            {
                ULONG addr = inet_addr(ip->IpAddress.String), m = inet_addr(ip->IpMask.String);
                if (!addr || addr == INADDR_NONE || (addr & 0xFF) == 127 || (addr & 0xFFFF) == 0xFEA9 || !m)
                    continue;
                const char *gateway = a->GatewayList.IpAddress.String;
                int score = 1 + (gateway[0] && strcmp(gateway, "0.0.0.0") ? 4 : 0);
                if ((addr & 0xFF) == 10 || (addr & 0xFFFF) == 0xA8C0 || ((addr & 0xFF) == 172 && (addr >> 8 & 0xF0) == 16))
                    score += 2;
                if (net[0] && strncmp(ip->IpAddress.String, net, strlen(net)))
                    score = 0;
                if (score > best)
                {
                    best = score;
                    *mine = addr;
                    *mask = m;
                }
            }
        }
    free(cards);
    return best;
}

static int before(const Cabinet &a, const Cabinet &b)
{
    int wa = a.wish > 0 ? a.wish : 99, wb = b.wish > 0 ? b.wish : 99;
    if (wa != wb)
        return wa < wb;
    return a.ip != b.ip ? ntohl(a.ip) < ntohl(b.ip) : a.tag < b.tag;
}

// The group this PC is of among all of those heard (itself the first), in the numbers' order, and the
// moment its search ends
static int group(const Cabinet *heard, int count, int wait, Cabinet *out, DWORD *end)
{
    Cabinet all[PEERS + 1];
    int n = 0;
    DWORD now = GetTickCount();
    for (int i = 0; i < count; i++)
        if (heard[i].me || now - heard[i].seen < 3000)
            all[n++] = heard[i];
    int window = wait > LATE ? wait - LATE : 0;
    DWORD first;
    for (;;)
    {
        first = all[0].start;
        for (int i = 1; i < n; i++)
            if ((int)(all[i].start - first) < 0)
                first = all[i].start;
        if ((int)(all[0].start - first) <= window)
            break;
        // Started too late for those: they go without this PC, which looks on
        int k = 0;
        for (int i = 0; i < n; i++)
            if ((int)(all[i].start - first) > window)
                all[k++] = all[i];
        n = k;
    }
    *end = first + wait;
    int m = 0;
    for (int i = 0; i < n; i++)
        if ((int)(all[i].start - first) <= window)
        {
            int at = m++;
            for (; at > 0 && before(all[i], out[at - 1]); at--)
                out[at] = out[at - 1];
            out[at] = all[i];
        }
    return m;
}

int wl_autolink(const char *game, int wait, const char *net, int wish, char *list, size_t size, int *cabinet,
                void (*say)(const char *fmt, ...))
{
    list[0] = 0;
    *cabinet = 0;
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa))
        return 0;
    Cabinet heard[PEERS + 1] = {}, seats[PEERS + 1];
    int count = 1, n = 1;
    ULONG mask = 0;
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    heard[0].me = 1;
    heard[0].wish = wish;
    heard[0].start = GetTickCount();
    heard[0].tag = (unsigned)(c.LowPart ^ GetCurrentProcessId() << 16 ^ GetTickCount() * 2654435761u);
    SOCKET s = INVALID_SOCKET;
    sockaddr_in a = {}, to = {};
    a.sin_family = to.sin_family = AF_INET;
    a.sin_port = to.sin_port = htons(SEARCH_PORT);
    BOOL on = TRUE;
    if (!network_card(net, &heard[0].ip, &mask))
        say("windowsloader: LINK = AUTO: no network card for it: the cabinet stays alone\n");
    else if ((s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP)) == INVALID_SOCKET || setsockopt(s, SOL_SOCKET, SO_BROADCAST, (const char *)&on, sizeof on) ||
             setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&on, sizeof on) || // two games on one PC (a test)
             bind(s, (const sockaddr *)&a, sizeof a))
    {
        say("windowsloader: LINK = AUTO: UDP port %d not opened (%d): the cabinet stays alone\n", SEARCH_PORT, WSAGetLastError());
        if (s != INVALID_SOCKET)
            closesocket(s);
        s = INVALID_SOCKET;
    }
    if (s != INVALID_SOCKET)
    {
        to.sin_addr.s_addr = heard[0].ip | ~mask;
        say("windowsloader: LINK = AUTO: the other cabinets starting %s looked for, %d s\n", game, wait / 1000);
        DWORD end = heard[0].start + wait, full = 0, said = heard[0].start - 1000;
        for (;;)
        {
            DWORD now = GetTickCount();
            char msg[160];
            if (now - said >= 250)
            {
                int len = snprintf(msg, sizeof msg, "WLSEAT1 %s %u %d %lu", game, heard[0].tag, wish, now - heard[0].start);
                sendto(s, msg, len, 0, (const sockaddr *)&to, sizeof to);
                said = now;
            }
            fd_set set;
            FD_ZERO(&set);
            FD_SET(s, &set);
            timeval tv = {0, 50000};
            if (select(0, &set, NULL, NULL, &tv) > 0)
            {
                sockaddr_in from = {};
                int fromLen = sizeof from, len = recvfrom(s, msg, sizeof msg - 1, 0, (sockaddr *)&from, &fromLen), w = 0;
                char name[64];
                unsigned tag = 0;
                unsigned long age = 0;
                msg[len > 0 ? len : 0] = 0;
                if (len > 0 && sscanf_s(msg, "WLSEAT1 %63s %u %d %lu", name, (unsigned)sizeof name, &tag, &w, &age) == 4 && !_stricmp(name, game) &&
                    tag != heard[0].tag && (from.sin_addr.s_addr & mask) == (heard[0].ip & mask))
                {
                    int i = 1;
                    while (i < count && heard[i].tag != tag)
                        i++;
                    if (i == count && count <= PEERS)
                    {
                        count++;
                        heard[i] = {from.sin_addr.s_addr, tag, w, GetTickCount() - (DWORD)age, 0, 0};
                        say("windowsloader: LINK = AUTO: %s found\n", inet_ntoa(from.sin_addr));
                    }
                    if (i < count)
                        heard[i].seen = GetTickCount();
                }
            }
            n = group(heard, count, wait, seats, &end);
            now = GetTickCount();
            if (n < CABINETS)
                full = 0;
            else if (!full)
                full = now;
            if ((int)(now - end) >= 0 || (full && now - full >= LATE))
                break;
        }
        closesocket(s);
    }
    WSACleanup();
    if (n > CABINETS)
        n = CABINETS;
    for (int i = 0; i < n; i++)
        if (s != INVALID_SOCKET && seats[i].me)
            *cabinet = i + 1;
    if (n < 2 || !*cabinet) // nobody, or a fifth cabinet
    {
        *cabinet = 0;
        say("windowsloader: LINK = AUTO: %s: the cabinet plays alone\n", s == INVALID_SOCKET ? "no search" : "no other cabinet, or no seat left");
        return 0;
    }
    for (int i = 0; i < n; i++)
    {
        in_addr ip;
        ip.s_addr = seats[i].ip;
        if (i)
            strcat_s(list, size, ",");
        strcat_s(list, size, inet_ntoa(ip));
    }
    say("windowsloader: LINK = AUTO: cabinet %d of %d (%s)\n", *cabinet, n, list);
    return n;
}

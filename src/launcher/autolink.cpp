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
// Each PC says what it does on UDP SEARCH_PORT: "WLSEAT2 <game> <its tag> <its wish> <state> <leader's
// tag> <version> <address:tag,...>". A PC judging alone who is in the group would now and then be linked
// with a cabinet which is not with it: closed or started again meanwhile, its start at the time limit,
// another LINK_WAIT, a firewall that lets it speak and not hear. So the group is agreed upon:
// - L, looking: until `wait` ms after its own start, or until four PCs have been there for FULL ms.
// - P, proposing: the first to get there leads. It names those it hears, in the cabinets' order. Two at
//   once: the lowest address leads.
// - Y, yes: named by a leader, a PC follows it alone for as long as it hears it.
// - G, going: the leader once all have said yes to the same list, then each one hearing it.
// A PC which says yes no more, or never did, is left out and the list made again.
//
// The numbers: each cabinet's wish when the group is large enough for it and nobody else has it, then
// the free ones in the addresses' order.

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
#define FULL 1500    // ms with four PCs there: no other is waited for
#define SILENT 1500  // ms: a PC closed (six messages or more lost in a row are not chance)
#define REFUSED 2000 // ms: a PC heard which does not answer
#define FRESH 500    // ms: an older yes may be a closed PC's; a leader not heard for as long has its answer
#define NEVER 20000  // ms: the game starts in any case
#define LAST 1000    // ms: a leader may still go with this PC's last yes

struct Group
{
    unsigned leader; // its tag
    int version, n;
    ULONG ip[CABINETS]; // in the cabinets' order
    unsigned tag[CABINETS];
};

struct Cabinet
{
    ULONG ip;
    unsigned tag;
    int wish;
    DWORD seen;
    char state;
    int out;     // gone with others, or does not answer
    Group group; // the one it says
    DWORD asked, yes; // when this PC first named it, when it last agreed; 0 none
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
    return a.ip != b.ip ? ntohl(a.ip) < ntohl(b.ip) : a.tag < b.tag;
}

static int names(const Group &g, const Cabinet &c)
{
    for (int i = 0; i < g.n; i++)
        if (g.tag[i] == c.tag && g.ip[i] == c.ip)
            return i + 1;
    return 0;
}

// The leader's group: itself and those it hears, those with a wish first when they are too many. Returns
// 1 when it is no longer the same
static int propose(Cabinet *heard, int count, Group *group)
{
    const Cabinet *in[CABINETS] = {&heard[0]}, *place[CABINETS] = {};
    int n = 1, given[CABINETS] = {}, same = 1;
    DWORD now = GetTickCount();
    for (; n < CABINETS; n++)
    {
        const Cabinet *next = NULL;
        for (int i = 1; i < count; i++)
        {
            int taken = heard[i].out || now - heard[i].seen >= SILENT;
            for (int k = 1; k < n; k++)
                taken |= in[k] == &heard[i];
            int wish = heard[i].wish > 0 ? heard[i].wish : 99, best = next && next->wish > 0 ? next->wish : 99;
            if (!taken && (!next || wish < best || (wish == best && before(heard[i], *next))))
                next = &heard[i];
        }
        if (!next)
            break;
        in[n] = next;
    }
    // By address, for the wishes too: two PCs with the same one
    for (int i = 1; i < n; i++)
        for (int k = i; k > 0 && before(*in[k], *in[k - 1]); k--)
        {
            const Cabinet *c = in[k];
            in[k] = in[k - 1];
            in[k - 1] = c;
        }
    for (int i = 0; i < n; i++)
        if (in[i]->wish >= 1 && in[i]->wish <= n && !place[in[i]->wish - 1])
        {
            place[in[i]->wish - 1] = in[i];
            given[i] = 1;
        }
    for (int i = 0, k = 0; i < n; i++)
        if (!given[i])
        {
            while (place[k])
                k++;
            place[k] = in[i];
        }
    for (int i = 0; i < n; i++)
        same &= group->n == n && group->ip[i] == place[i]->ip && group->tag[i] == place[i]->tag;
    if (same)
        return 0;
    for (int i = 0; i < n; i++)
    {
        group->ip[i] = place[i]->ip;
        group->tag[i] = place[i]->tag;
    }
    group->n = n;
    group->leader = heard[0].tag;
    return 1;
}

static int message(const char *game, const Cabinet &me, char *out, size_t size)
{
    int len = snprintf(out, size, "WLSEAT2 %s %u %d %c %u %d ", game, me.tag, me.wish, me.state, me.group.leader, me.group.version);
    if (me.state != 'P' && me.state != 'G')
        return len + snprintf(out + len, size - len, "-");
    for (int i = 0; i < me.group.n; i++)
    {
        in_addr ip;
        ip.s_addr = me.group.ip[i];
        len += snprintf(out + len, size - len, "%s%s:%u", i ? "," : "", inet_ntoa(ip), me.group.tag[i]);
    }
    return len;
}

static int parse(const char *msg, const char *game, Cabinet *c)
{
    char name[64], list[160];
    if (sscanf_s(msg, "WLSEAT2 %63s %u %d %c %u %d %159s", name, (unsigned)sizeof name, &c->tag, &c->wish, &c->state, 1u, &c->group.leader,
                 &c->group.version, list, (unsigned)sizeof list) != 7 || _stricmp(name, game))
        return 0;
    if (c->wish < 1 || c->wish > CABINETS) // a place no group has
        c->wish = 0;
    c->group.n = 0;
    if (c->state != 'P' && c->state != 'G')
        return 1;
    for (const char *p = list; p && c->group.n < CABINETS; p = strchr(p, ','), p = p ? p + 1 : NULL)
    {
        char ip[16];
        if (sscanf_s(p, "%15[0-9.]:%u", ip, (unsigned)sizeof ip, &c->group.tag[c->group.n]) != 2)
            return 0;
        c->group.ip[c->group.n++] = inet_addr(ip);
    }
    return 1;
}

// The search, until the group is agreed upon: this PC's place in it, 0 alone
static int agree(SOCKET s, SOCKET out, const char *game, int wait, ULONG mask, Cabinet *heard, void (*say)(const char *fmt, ...))
{
    Cabinet &me = heard[0];
    sockaddr_in to = {};
    to.sin_family = AF_INET;
    to.sin_port = htons(SEARCH_PORT);
    to.sin_addr.s_addr = me.ip | ~mask;
    const DWORD end = GetTickCount() + wait;
    DWORD full = 0, said = 0, went = 0;
    int count = 1, changed = 1, version = 0;
    for (;;)
    {
        DWORD now = GetTickCount();
        const int over = (int)(now - end) >= 0, late = over && now - end >= NEVER && me.state != 'G';
        if (late && now - end >= NEVER + LAST)
        {
            say("windowsloader: LINK = AUTO: the cabinets found do not agree\n");
            return 0;
        }
        if (me.state == 'Y')
        {
            int there = 0;
            for (int i = 1; i < count; i++)
                there |= heard[i].tag == me.group.leader && now - heard[i].seen < SILENT;
            if (!there)
                me.state = 'L';
        }
        if (me.state == 'L' && !late)
        {
            int there = 1, lowest = 1;
            for (int i = 1; i < count; i++)
                if (!heard[i].out && now - heard[i].seen < SILENT)
                {
                    there++;
                    lowest &= before(me, heard[i]);
                }
            full = there < CABINETS ? 0 : full ? full : now;
            if (over || (full && lowest && now - full >= FULL))
            {
                me.state = 'P';
                me.group.n = 0;
                for (int i = 1; i < count; i++)
                    heard[i].asked = heard[i].yes = 0;
            }
        }
        if (me.state == 'P' && !late)
        {
            for (int i = 1; i < count; i++)
                if (names(me.group, heard[i]) && now - heard[i].seen < SILENT && now - (heard[i].yes ? heard[i].yes : heard[i].asked) >= REFUSED)
                {
                    in_addr ip;
                    ip.s_addr = heard[i].ip;
                    say("windowsloader: LINK = AUTO: %s left out: it does not answer (its firewall, or a link of its own)\n", inet_ntoa(ip));
                    heard[i].out = 1;
                }
            const Group last = me.group;
            if (propose(heard, count, &me.group))
            {
                me.group.version = ++version;
                changed = 1;
                for (int i = 1; i < count; i++)
                    if (names(me.group, heard[i]) && !names(last, heard[i])) // back after a silence, too
                    {
                        heard[i].asked = now;
                        heard[i].yes = 0;
                    }
            }
            int all = 1;
            for (int i = 1; i < count; i++)
                if (names(me.group, heard[i]))
                    all &= heard[i].state == 'Y' && heard[i].group.leader == me.tag && heard[i].group.version == me.group.version && now - heard[i].seen < FRESH;
            if (me.group.n == 1)
            {
                if (over)
                    return 0;
                me.state = 'L'; // four were there, and left
            }
            else if (all)
            {
                me.state = 'G';
                went = now;
                changed = 1;
            }
        }
        if (me.state == 'G')
        {
            const int leads = me.group.leader == me.tag;
            int going = 1, asks = now - went < FRESH;
            for (int i = 1; i < count; i++)
                if (leads)
                    going += names(me.group, heard[i]) && heard[i].state == 'G' && heard[i].group.leader == me.tag;
                else
                    asks |= heard[i].tag == me.group.leader && now - heard[i].seen < FRESH;
            // The others know it from the leader, and the leader from them: neither leaves at once. A leader still
            // heard has not all its answers
            if (leads ? going == me.group.n || (now - went >= REFUSED && going > 1) : !asks || now - went >= REFUSED)
                return names(me.group, me);
            if (leads && now - went >= REFUSED) // closed just after their yes
            {
                for (int i = 1; i < count; i++)
                    heard[i].out |= names(me.group, heard[i]) != 0;
                me.state = 'P';
            }
        }
        char msg[256];
        if (!late && (changed || now - said >= (me.state == 'L' ? 250u : 100u)))
        {
            sendto(out, msg, message(game, me, msg, sizeof msg), 0, (const sockaddr *)&to, sizeof to);
            said = now;
            changed = 0;
        }
        fd_set set;
        FD_ZERO(&set);
        FD_SET(s, &set);
        timeval tv = {0, 50000};
        if (select(0, &set, NULL, NULL, &tv) <= 0)
            continue;
        sockaddr_in from = {};
        int fromLen = sizeof from, len = recvfrom(s, msg, sizeof msg - 1, 0, (sockaddr *)&from, &fromLen);
        msg[len > 0 ? len : 0] = 0;
        Cabinet c = {};
        c.ip = from.sin_addr.s_addr;
        if (len <= 0 || !parse(msg, game, &c) || c.tag == me.tag || (c.ip & mask) != (me.ip & mask))
            continue;
        int i = 1;
        while (i < count && (heard[i].tag != c.tag || heard[i].ip != c.ip))
            i++;
        if (i > PEERS)
            continue;
        if (i == count)
        {
            count++;
            say("windowsloader: LINK = AUTO: %s found\n", inet_ntoa(from.sin_addr));
        }
        c.seen = now = GetTickCount();
        c.out = heard[i].out;
        c.asked = heard[i].asked;
        c.yes = c.state == 'Y' && c.group.leader == me.tag ? now : heard[i].yes;
        const int named = names(c.group, me);
        if (c.state == 'G' && !named)
            c.out = 1;
        heard[i] = c;
        if (me.state == 'G')
            continue;
        if (c.state == 'G' && named) // it goes with this PC's yes
        {
            me.group = c.group;
            me.state = 'G';
            went = now;
            changed = 1;
        }
        else if (c.state == 'P' && named && (me.state == 'L' || (me.state == 'P' && before(c, me)) || (me.state == 'Y' && me.group.leader == c.tag)))
        {
            changed |= me.state != 'Y' || me.group.version != c.group.version;
            me.group = c.group;
            me.state = 'Y';
        }
        else if (me.state == 'Y' && me.group.leader == c.tag) // it follows another, or left this PC out
            me.state = 'L';
    }
}

int wl_autolink(const char *game, int wait, const char *net, int wish, char *list, size_t size, int *cabinet,
                void (*say)(const char *fmt, ...))
{
    list[0] = 0;
    *cabinet = 0;
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa))
        return 0;
    Cabinet heard[PEERS + 1] = {}; // this PC the first
    ULONG mask = 0;
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    heard[0].wish = wish >= 1 && wish <= CABINETS ? wish : 0;
    heard[0].state = 'L';
    SOCKET s = INVALID_SOCKET, out = INVALID_SOCKET;
    sockaddr_in a = {}, mine = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(SEARCH_PORT);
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
    // Sent from that card's address, the one the others put in the list: with two cards on the network Windows
    // would choose by itself
    mine.sin_family = AF_INET;
    mine.sin_addr.s_addr = heard[0].ip;
    if (s != INVALID_SOCKET && ((out = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP)) == INVALID_SOCKET ||
                                setsockopt(out, SOL_SOCKET, SO_BROADCAST, (const char *)&on, sizeof on) || bind(out, (const sockaddr *)&mine, sizeof mine)))
    {
        say("windowsloader: LINK = AUTO: %s not opened (%d): the cabinet stays alone\n", inet_ntoa(mine.sin_addr), WSAGetLastError());
        if (out != INVALID_SOCKET)
            closesocket(out);
        closesocket(s);
        s = INVALID_SOCKET;
    }
    if (s != INVALID_SOCKET)
    {
        // Two PCs started by the same script may have the same clock and process number
        heard[0].tag = (unsigned)(c.LowPart ^ GetCurrentProcessId() << 16 ^ GetTickCount() * 2654435761u ^ ntohl(heard[0].ip) * 40503u);
        say("windowsloader: LINK = AUTO: the other cabinets starting %s looked for, %d s\n", game, wait / 1000);
        *cabinet = agree(s, out, game, wait, mask, heard, say);
        closesocket(out);
        closesocket(s);
    }
    WSACleanup();
    if (!*cabinet)
    {
        say("windowsloader: LINK = AUTO: %s: the cabinet plays alone\n", s == INVALID_SOCKET ? "no search" : "no group of cabinets");
        return 0;
    }
    const Group &group = heard[0].group;
    for (int i = 0; i < group.n; i++)
    {
        in_addr ip;
        ip.s_addr = group.ip[i];
        if (i)
            strcat_s(list, size, ",");
        strcat_s(list, size, inet_ntoa(ip));
    }
    say("windowsloader: LINK = AUTO: cabinet %d of %d (%s)\n", *cabinet, group.n, list);
    return group.n;
}

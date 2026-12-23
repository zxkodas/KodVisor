#include "tests_web.h"

#include <winsock2.h>
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#pragma comment(lib, "ws2_32.lib")

#define TEXT_SIZE 5000000

static const char page[] =
    "<html><script>\r\n"
    "var web = new ActiveXObject('Microsoft.XMLHTTP');\r\n"
    "web.open('GET', '/text', false); web.send();\r\n"
    "var text = web.responseText;\r\n"
    "web.open('POST', '/back', false); web.send(text);\r\n"
    "window.close();\r\n"
    "</script></html>";

static SOCKET listener;
static char *text; // different everywhere, so a lost or a doubled piece is noticed
static char requests[1024]; // the first lines of all requests
static volatile LONG good_echoes;

static bool send_all(SOCKET guest, const char *bytes, int size)
{
    while (size > 0) {
        int sent = send(guest, bytes, size, 0);
        if (sent <= 0) return false;
        bytes += sent;
        size -= sent;
    }
    return true;
}

static void answer(SOCKET guest, const char *kind, const char *bytes, int size)
{
    char header[200];
    snprintf(header, sizeof(header), "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %d\r\n"
             "Connection: close\r\n\r\n", kind, size);
    if (send_all(guest, header, (int)strlen(header))) send_all(guest, bytes, size);
}

// Compares what comes with the text. "bytes" has the first part of it already.
static bool is_echo(SOCKET guest, char *bytes, int room, int size)
{
    int done = 0;
    while (size > 0 && done + size <= TEXT_SIZE && memcmp(text + done, bytes, size) == 0) {
        done += size;
        if (done == TEXT_SIZE) return true;
        size = recv(guest, bytes, room, 0);
    }
    printf("After %d bytes, the guest sent something else\n", done);
    return false;
}

static void serve(SOCKET guest)
{
    static char request[65536];
    int size = 0;
    char *end = NULL; // of the header
    while (!end && size < sizeof(request) - 1) {
        int count = recv(guest, request + size, sizeof(request) - 1 - size, 0);
        if (count <= 0) return;
        size += count;
        request[size] = 0;
        end = strstr(request, "\r\n\r\n");
    }
    if (!end) return;
    size_t used = strlen(requests);
    snprintf(requests + used, sizeof(requests) - used, "%.*s\n", (int)strcspn(request, "\r"), request);
    if (strncmp(request, "POST ", 5) == 0) {
        size -= (int)(end + 4 - request);
        memmove(request, end + 4, size);
        // The guest may send its text only after the header.
        if (size == 0) size = recv(guest, request, sizeof(request), 0);
        if (is_echo(guest, request, sizeof(request), size)) InterlockedIncrement(&good_echoes);
        answer(guest, "text/plain", "thanks", 6);
    } else if (strncmp(request, "GET /text ", 10) == 0) {
        answer(guest, "text/plain", text, TEXT_SIZE);
    } else {
        answer(guest, "text/html", page, sizeof(page) - 1);
    }
}

static DWORD WINAPI run_server(void *unused)
{
    (void)unused;
    for (;;) {
        SOCKET guest = accept(listener, NULL, NULL);
        if (guest == INVALID_SOCKET) return 0;
        serve(guest);
        shutdown(guest, SD_SEND);
        closesocket(guest);
    }
}

int web_start(void)
{
    WSADATA data;
    struct sockaddr_in address = {.sin_family = AF_INET}; // port 0: any free one
    int size = sizeof(address);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    text = malloc(TEXT_SIZE);
    if (!text || WSAStartup(MAKEWORD(2, 2), &data) != 0) return 0;
    uint32_t number = 1;
    for (int i = 0; i < TEXT_SIZE; i++) {
        number = number * 1103515245 + 12345; // the usual simple way to get mixed numbers
        text[i] = 'a' + (number >> 16) % 26;
    }
    listener = socket(AF_INET, SOCK_STREAM, 0);
    if (listener == INVALID_SOCKET || bind(listener, (struct sockaddr *)&address, size) != 0
        || listen(listener, 8) != 0 || getsockname(listener, (struct sockaddr *)&address, &size) != 0
        || !CreateThread(NULL, 0, run_server, NULL, 0, NULL)) return 0;
    return ntohs(address.sin_port);
}

bool web_expect_echo(int milliseconds)
{
    for (ULONGLONG start = GetTickCount64(); GetTickCount64() - start < (ULONGLONG)milliseconds; Sleep(50)) {
        if (good_echoes) return true;
    }
    printf("The text didn't come back. The guest asked for:\n%s", requests);
    return false;
}

bool web_expect_request(const char *address, int milliseconds)
{
    for (ULONGLONG start = GetTickCount64(); GetTickCount64() - start < (ULONGLONG)milliseconds; Sleep(50)) {
        if (strstr(requests, address)) return true;
    }
    printf("The guest didn't ask for %s, but for:\n%s", address, requests);
    return false;
}

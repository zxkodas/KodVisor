// A tiny web server for the tests, which only this PC can reach. A guest gets there with
// --share-port, at 10.0.2.2. So a test can check that a real system uses the network well.
#ifndef TESTS_WEB_H
#define TESTS_WEB_H

#include <stdbool.h>

// Starts the server and returns its port, or 0 if it can't.
int web_start(void);

// Every address of the server gives a page with a script for "mshta", a program of Windows. The
// script gets a text of 5 MB and sends it back. This waits until all of it came back unchanged.
bool web_expect_echo(int milliseconds);

// Waits until the guest asks for this address, for example "/hello".
bool web_expect_request(const char *address, int milliseconds);

#endif

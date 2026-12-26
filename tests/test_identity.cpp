/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// test_identity.cpp - does the device's code take an identity that the PC setup made?
//   test_identity <folder>
//
#include <stdio.h>
#include <string>
#include "../platform/shared/pairapp.h"

class App : public PairApp
{
public:
    virtual void OnLog(const std::string &text) { printf("%s\n", text.c_str()); }
    virtual void OnSetupKey(const std::string &) {}
};

int main(int argc, char **argv)
{
    App app;

    if (argc != 2 || !app.Open(argv[1], false)) {
        printf("identity: FAILED\n");
        return 1;
    }
    printf("identity: passed\n");
    return 0;
}

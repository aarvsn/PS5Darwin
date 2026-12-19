// SPDX-License-Identifier: GPL-3.0-or-later
// PS5Darwin tests: the runner. The framework (from PS5Droid, unchanged) lets
// tests self-register with PS5DROID_TEST(name); this main just runs them.
#include "test_framework.h"
int main() { return testfw::run_all() ? 0 : 1; }

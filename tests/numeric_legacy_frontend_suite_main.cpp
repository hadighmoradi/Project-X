// SPDX-FileCopyrightText: 2026 Hector Moradi
// SPDX-License-Identifier: GPL-3.0-or-later
#include "test_report.hpp"

#include <iostream>

void run_semantic_tests(int& passed, int& failed);
void run_module_tests(int& passed, int& failed);

int main() {
    int passed = 0;
    int failed = 0;
    run_semantic_tests(passed, failed);
    run_module_tests(passed, failed);
    const std::string report_dir = xfrontend_test_report::env_or(
        "X_TEST_REPORT_DIR", "build\\reports\\numeric-legacy-frontend");
    xfrontend_test_report::write_reports(report_dir, passed, failed);
    if (passed + failed == 0) {
        std::cerr << "No legacy frontend tests matched X_TEST_FILTER.\n";
        return 2;
    }
    std::cout << "Legacy Semantic/Module Regression: " << passed << " passed, "
              << failed << " failed, " << (passed + failed) << " executed\n";
    return failed == 0 ? 0 : 1;
}

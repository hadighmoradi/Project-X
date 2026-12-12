// SPDX-FileCopyrightText: 2026 Hector Moradi
// SPDX-License-Identifier: GPL-3.0-or-later
#include "test_report.hpp"

#include <iostream>

void run_numeric_semantic_tests(int& passed, int& failed);

int main() {
    int passed = 0;
    int failed = 0;
    run_numeric_semantic_tests(passed, failed);
    const std::string report_dir = xfrontend_test_report::env_or(
        "X_TEST_REPORT_DIR", "build\\reports\\numeric-semantics");
    xfrontend_test_report::write_reports(report_dir, passed, failed);
    if (passed + failed == 0) {
        std::cerr << "No numeric semantic tests matched X_TEST_FILTER.\n";
        return 2;
    }
    std::cout << "Numeric Semantic Integration: " << passed << " passed, "
              << failed << " failed, " << (passed + failed) << " executed\n";
    return failed == 0 ? 0 : 1;
}

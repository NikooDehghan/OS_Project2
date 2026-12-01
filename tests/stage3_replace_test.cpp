
#include "../src/stages.cpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

struct TestCase {
    std::string name;
    std::vector<double> values;
    std::vector<std::uint8_t> mask;
    std::vector<double> expected;
};

bool approximately_equal(double a, double b) {
    return std::fabs(a - b) <= 1e-12;
}

bool run_test(const TestCase& test) {
    std::vector<double> result;

    if (!replace_outliers(
            test.values,
            test.mask,
            result)) {
        return false;
    }

    if (result.size() != test.expected.size()) {
        return false;
    }

    for (std::size_t i = 0; i < result.size(); ++i) {
        if (!approximately_equal(
                result[i],
                test.expected[i])) {
            return false;
        }
    }

    return true;
}

int main() {
    const std::vector<TestCase> tests = {

        {
            "Two healthy neighbors",
            {0.1, 0.9, 0.3},
            {0, 1, 0},
            {0.1, 0.2, 0.3}
        },

        {
            "Only left neighbor",
            {0.1, 0.9},
            {0, 1},
            {0.1, 0.1}
        },

        {
            "Only right neighbor",
            {0.9, 0.3},
            {1, 0},
            {0.3, 0.3}
        },

        {
            "All samples are outliers",
            {0.2, 0.5, 0.8},
            {1, 1, 1},
            {0.0, 0.0, 0.0}
        },

        {
            "Consecutive outliers",
            {0.1, 0.9, 0.8, 0.4},
            {0, 1, 1, 0},
            {0.1, 0.25, 0.25, 0.4}
        },

        {
            "No outliers",
            {0.1, 0.2, 0.3},
            {0, 0, 0},
            {0.1, 0.2, 0.3}
        }
    };

    int passed = 0;

    for (const auto& test : tests) {
        const bool success = run_test(test);

        std::cout
            << (success ? "[PASS] " : "[FAIL] ")
            << test.name << '\n';

        if (success) {
            ++passed;
        }
    }

    std::cout << "\nOutlier replacement: "
              << passed << "/" << tests.size()
              << " passed\n";

    return passed == static_cast<int>(tests.size()) ? 0 : 1;
}

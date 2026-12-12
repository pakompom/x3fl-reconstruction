#pragma once

#include <algorithm>
#include <cstddef>
#include <span>

namespace x3::system {

// The order of equal keys affects Story arrays, collision candidates and duplicate catalog entries.
// shortsort and qsort in the CRT linked into X3FL.exe. Windows 0x0052c6d0, 0x0052c7b0
template <class T, class Compare> void nativeSort(std::span<T> items, const Compare& compare) {
    while (items.size() > 8) {
        const auto high = static_cast<std::ptrdiff_t>(items.size() - 1);
        std::ptrdiff_t middle = items.size() / 2;
        if (compare(items.front(), items[middle]) > 0) {
            std::swap(items.front(), items[middle]);
        }
        if (compare(items.front(), items.back()) > 0) {
            std::swap(items.front(), items.back());
        }
        if (compare(items[middle], items.back()) > 0) {
            std::swap(items[middle], items.back());
        }

        std::ptrdiff_t left = 0;
        std::ptrdiff_t right = high;
        for (;;) {
            // Keep the pivot with its record when a swap crosses it. Equal records
            // move on the left scan, while the right scan stops as soon as it reaches the pivot.
            do {
                ++left;
            } while (left <= high && (left == middle || compare(items[left], items[middle]) <= 0));
            do {
                --right;
            } while (right > middle && compare(items[right], items[middle]) > 0);
            if (right < left) {
                break;
            }
            std::swap(items[left], items[right]);
            if (right == middle) {
                middle = left;
            }
        }
        // The equal run preceding the partition is already in its final positions.
        while (right > 0 && (right == middle || compare(items[right], items[middle]) == 0)) {
            --right;
        }
        auto lowPart = items.first(right + 1);
        auto highPart = items.subspan(left);
        if (lowPart.size() < highPart.size()) {
            nativeSort(lowPart, compare);
            items = highPart;
        } else {
            nativeSort(highPart, compare);
            items = lowPart;
        }
    }
    // ORIGINAL_BEHAVIOR: [port] For eight or fewer records, the Windows CRT moves the first maximum to the
    // back, even for ties.
    while (items.size() > 1) {
        std::size_t maximum = 0;
        for (std::size_t i = 1; i < items.size(); ++i) {
            if (compare(items[i], items[maximum]) > 0) {
                maximum = i;
            }
        }
        std::swap(items[maximum], items.back());
        items = items.first(items.size() - 1);
    }
}

} // namespace x3::system

/*
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>

template<class T, std::size_t Capacity>
class KeyList {
public:
    std::size_t size() const { return size_; }
    bool empty() const { return size_ == 0; }
    const T& operator[](std::size_t index) const { return entries_[index]; }
    const T* begin() const { return entries_.data(); }
    const T* end() const { return begin() + size_; }
    T* begin() { return entries_.data(); }
    T* end() { return begin() + size_; }
    void clear() { size_ = 0; }

    void push_back(const T& entry) {
        if (size_ < Capacity) entries_[size_++] = entry;
    }

    void erase(T* entry) {
        std::move(entry + 1, end(), entry);
        --size_;
    }

private:
    std::array<T, Capacity> entries_{};
    std::size_t size_ = 0;
};

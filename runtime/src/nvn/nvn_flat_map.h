#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace nx::nvn {

inline uint64_t flat_mix64(uint64_t x) {
    x ^= x >> 30;
    x *= 0xBF58476D1CE4E5B9ull;
    x ^= x >> 27;
    x *= 0x94D049BB133111EBull;
    x ^= x >> 31;
    return x;
}

inline uint64_t flat_hash_bytes(const void* data, size_t len) {
    const auto* p = static_cast<const uint8_t*>(data);
    uint64_t h = 0xCBF29CE484222325ull;
    for (size_t i = 0; i < len; i++) {
        h ^= p[i];
        h *= 0x100000001B3ull;
    }
    return flat_mix64(h);
}

struct FlatIntHash {
    template <typename T>
    size_t operator()(T v) const noexcept {
        if constexpr (std::is_pointer_v<T>) {
            return static_cast<size_t>(flat_mix64(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(v))));
        } else {
            return static_cast<size_t>(flat_mix64(static_cast<uint64_t>(v)));
        }
    }
};

struct FlatStringHash {
    size_t operator()(const std::string& s) const noexcept {
        return static_cast<size_t>(flat_hash_bytes(s.data(), s.size()));
    }
};

// Open-addressing linear-probing hash map with power-of-2 capacity and tombstone-free backward-shift deletion.
// Single-entry erase(iterator) returns void; use erase_if(pred) for multi-entry conditional erasure.
template <typename K, typename V, typename Hash = std::hash<K>, typename KeyEqual = std::equal_to<K>>
class FlatMap {
   public:
    using value_type = std::pair<K, V>;

   private:
    struct Slot {
        bool occupied = false;
        uint64_t hash = 0;
        value_type kv{};
    };

    std::vector<Slot> slots_;
    size_t size_ = 0;
    Hash hash_{};
    KeyEqual eq_{};

    static size_t next_pow2(size_t n) {
        size_t c = 16;
        while (c < n) c <<= 1;
        return c;
    }

    uint64_t hash_key(const K& key) const { return static_cast<uint64_t>(hash_(key)); }

    void rehash(size_t new_cap) {
        new_cap = next_pow2(new_cap);
        std::vector<Slot> old;
        old.swap(slots_);
        slots_.resize(new_cap);
        const size_t mask = new_cap - 1;
        for (Slot& s : old) {
            if (!s.occupied) continue;
            size_t idx = static_cast<size_t>(s.hash) & mask;
            while (slots_[idx].occupied) idx = (idx + 1) & mask;
            slots_[idx] = std::move(s);
        }
    }

    void maybe_grow() {
        if (slots_.empty()) {
            rehash(16);
        } else if ((size_ + 1) * 10 >= slots_.size() * 7) {
            rehash(slots_.size() * 2);
        }
    }

    void erase_at(size_t pos) {
        const size_t mask = slots_.size() - 1;
        size_t hole = pos;
        size_t cur = (hole + 1) & mask;
        while (slots_[cur].occupied) {
            const size_t ideal = static_cast<size_t>(slots_[cur].hash) & mask;
            if (((hole - ideal) & mask) < ((cur - ideal) & mask)) {
                slots_[hole] = std::move(slots_[cur]);
                hole = cur;
            }
            cur = (cur + 1) & mask;
        }
        slots_[hole].occupied = false;
        slots_[hole].hash = 0;
        slots_[hole].kv.first = K{};
        slots_[hole].kv.second = V{};
        size_--;
    }

   public:
    class iterator {
       public:
        iterator() = default;
        iterator(Slot* base, size_t idx, size_t cap) : base_(base), idx_(idx), cap_(cap) { skip_empty(); }
        value_type& operator*() const { return base_[idx_].kv; }
        value_type* operator->() const { return &base_[idx_].kv; }
        iterator& operator++() {
            idx_++;
            skip_empty();
            return *this;
        }
        bool operator==(const iterator& o) const { return idx_ == o.idx_ && base_ == o.base_; }
        bool operator!=(const iterator& o) const { return !(*this == o); }
        size_t slot_index() const { return idx_; }

       private:
        void skip_empty() {
            while (idx_ < cap_ && !base_[idx_].occupied) idx_++;
        }
        Slot* base_ = nullptr;
        size_t idx_ = 0;
        size_t cap_ = 0;
    };

    class const_iterator {
       public:
        const_iterator() = default;
        const_iterator(const Slot* base, size_t idx, size_t cap) : base_(base), idx_(idx), cap_(cap) { skip_empty(); }
        const value_type& operator*() const { return base_[idx_].kv; }
        const value_type* operator->() const { return &base_[idx_].kv; }
        const_iterator& operator++() {
            idx_++;
            skip_empty();
            return *this;
        }
        bool operator==(const const_iterator& o) const { return idx_ == o.idx_ && base_ == o.base_; }
        bool operator!=(const const_iterator& o) const { return !(*this == o); }

       private:
        void skip_empty() {
            while (idx_ < cap_ && !base_[idx_].occupied) idx_++;
        }
        const Slot* base_ = nullptr;
        size_t idx_ = 0;
        size_t cap_ = 0;
    };

    size_t size() const noexcept { return size_; }
    bool empty() const noexcept { return size_ == 0; }

    void clear() {
        slots_.clear();
        size_ = 0;
    }

    void reserve(size_t n) {
        if (n == 0) return;
        const size_t need = next_pow2((n * 10 + 6) / 7);
        if (need > slots_.size()) rehash(need);
    }

    iterator begin() { return iterator(slots_.data(), 0, slots_.size()); }
    iterator end() { return iterator(slots_.data(), slots_.size(), slots_.size()); }
    const_iterator begin() const { return const_iterator(slots_.data(), 0, slots_.size()); }
    const_iterator end() const { return const_iterator(slots_.data(), slots_.size(), slots_.size()); }

    iterator find(const K& key) {
        if (slots_.empty()) return end();
        const uint64_t h = hash_key(key);
        const size_t mask = slots_.size() - 1;
        size_t idx = static_cast<size_t>(h) & mask;
        for (;;) {
            Slot& s = slots_[idx];
            if (!s.occupied) return end();
            if (s.hash == h && eq_(s.kv.first, key)) return iterator(slots_.data(), idx, slots_.size());
            idx = (idx + 1) & mask;
        }
    }

    const_iterator find(const K& key) const {
        if (slots_.empty()) return end();
        const uint64_t h = hash_key(key);
        const size_t mask = slots_.size() - 1;
        size_t idx = static_cast<size_t>(h) & mask;
        for (;;) {
            const Slot& s = slots_[idx];
            if (!s.occupied) return end();
            if (s.hash == h && eq_(s.kv.first, key)) return const_iterator(slots_.data(), idx, slots_.size());
            idx = (idx + 1) & mask;
        }
    }

    size_t count(const K& key) const { return find(key) != end() ? 1u : 0u; }

    V& operator[](const K& key) {
        maybe_grow();
        const uint64_t h = hash_key(key);
        const size_t mask = slots_.size() - 1;
        size_t idx = static_cast<size_t>(h) & mask;
        for (;;) {
            Slot& s = slots_[idx];
            if (!s.occupied) {
                s.occupied = true;
                s.hash = h;
                s.kv.first = key;
                s.kv.second = V{};
                size_++;
                return s.kv.second;
            }
            if (s.hash == h && eq_(s.kv.first, key)) return s.kv.second;
            idx = (idx + 1) & mask;
        }
    }

    template <typename KeyArg, typename... Args>
    std::pair<iterator, bool> emplace(KeyArg&& key, Args&&... args) {
        maybe_grow();
        const uint64_t h = hash_key(key);
        const size_t mask = slots_.size() - 1;
        size_t idx = static_cast<size_t>(h) & mask;
        for (;;) {
            Slot& s = slots_[idx];
            if (!s.occupied) {
                s.occupied = true;
                s.hash = h;
                s.kv.first = std::forward<KeyArg>(key);
                s.kv.second = V(std::forward<Args>(args)...);
                size_++;
                return {iterator(slots_.data(), idx, slots_.size()), true};
            }
            if (s.hash == h && eq_(s.kv.first, key)) {
                return {iterator(slots_.data(), idx, slots_.size()), false};
            }
            idx = (idx + 1) & mask;
        }
    }

    bool erase(const K& key) {
        auto it = find(key);
        if (it == end()) return false;
        erase_at(it.slot_index());
        return true;
    }

    void erase(iterator it) {
        if (it == end()) return;
        erase_at(it.slot_index());
    }

    template <typename Pred>
    size_t erase_if(Pred&& pred) {
        if (slots_.empty()) return 0;
        size_t erased = 0;
        for (size_t i = 0; i < slots_.size(); i++) {
            Slot& s = slots_[i];
            if (!s.occupied) continue;
            if (pred(s.kv.first, s.kv.second)) {
                s.occupied = false;
                s.hash = 0;
                s.kv.first = K{};
                s.kv.second = V{};
                size_--;
                erased++;
            }
        }
        if (erased > 0) {
            if (size_ == 0) {
                slots_.clear();
            } else {
                rehash(slots_.size());
            }
        }
        return erased;
    }
};

}  // namespace nx::nvn

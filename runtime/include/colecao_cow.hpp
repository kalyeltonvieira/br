#pragma once

#include <cstddef>
#include <initializer_list>
#include <iterator>
#include <map>
#include <memory>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

namespace br {
namespace cow_detail {

template <typename T, typename = void>
struct Shareability {
    static bool check(const T&) noexcept { return true; }
};

template <typename T>
struct Shareability<T, std::void_t<decltype(std::declval<const T&>().cowCompartilhavel())>> {
    static bool check(const T& value) noexcept { return value.cowCompartilhavel(); }
};

} // namespace cow_detail

// Null storage represents an empty collection without allocating a control block.
// Copies of empty lists/records are therefore as cheap as copying a null pointer.
template <typename T>
class CowVector {
public:
    using value_type = T;
    using size_type = typename std::vector<T>::size_type;
    using const_iterator = typename std::vector<T>::const_iterator;

private:
    struct Storage {
        std::vector<T> values;
        bool shareable = true;
        Storage() = default;
        Storage(const Storage&) = default;
    };

    std::shared_ptr<Storage> storage_;

    static const Storage& emptyStorage() {
        static const Storage empty;
        return empty;
    }

    const Storage& data() const noexcept {
        return storage_ ? *storage_ : emptyStorage();
    }

    void detach() {
        if (!storage_) storage_ = std::make_shared<Storage>();
        else if (!storage_.unique()) storage_ = std::make_shared<Storage>(*storage_);
    }

    void inspect(const T& value) noexcept {
        if (!cow_detail::Shareability<T>::check(value)) storage_->shareable = false;
    }

    size_type offsetOf(const_iterator position) const {
        const auto& values = data().values;
        if (position < values.cbegin() || position > values.cend())
            throw std::out_of_range("CowVector iterator does not belong to storage");
        return static_cast<size_type>(position - values.cbegin());
    }

public:
    CowVector() noexcept = default;

    CowVector(std::initializer_list<T> values) {
        if (!values.size()) return;
        storage_ = std::make_shared<Storage>();
        storage_->values.insert(storage_->values.end(), values.begin(), values.end());
        for (const auto& value : storage_->values) inspect(value);
    }

    CowVector(const CowVector& other) {
        if (!other.storage_ || other.storage_->shareable) storage_ = other.storage_;
        else storage_ = std::make_shared<Storage>(*other.storage_);
    }

    CowVector(CowVector&&) noexcept = default;

    CowVector& operator=(const CowVector& other) {
        if (this == &other) return *this;
        if (!other.storage_ || other.storage_->shareable) storage_ = other.storage_;
        else storage_ = std::make_shared<Storage>(*other.storage_);
        return *this;
    }

    CowVector& operator=(CowVector&&) noexcept = default;

    size_type size() const noexcept { return data().values.size(); }
    size_type capacity() const noexcept { return data().values.capacity(); }
    bool empty() const noexcept { return data().values.empty(); }
    bool podeCompartilhar() const noexcept { return !storage_ || storage_->shareable; }

    const_iterator begin() noexcept { return data().values.cbegin(); }
    const_iterator end() noexcept { return data().values.cend(); }
    const_iterator begin() const noexcept { return data().values.cbegin(); }
    const_iterator end() const noexcept { return data().values.cend(); }
    const_iterator cbegin() const noexcept { return data().values.cbegin(); }
    const_iterator cend() const noexcept { return data().values.cend(); }

    const T& operator[](size_type index) const noexcept { return data().values[index]; }
    const T& operator[](size_type index) noexcept { return data().values[index]; }
    const T& at(size_type index) const { return data().values.at(index); }
    const T& at(size_type index) { return data().values.at(index); }
    const T& front() const { return data().values.front(); }
    const T& front() { return data().values.front(); }
    const T& back() const { return data().values.back(); }
    const T& back() { return data().values.back(); }

    T& mutavel(size_type index) {
        detach();
        storage_->shareable = false;
        return storage_->values.at(index);
    }

    void definir(size_type index, const T& value) {
        detach();
        storage_->values.at(index) = value;
        inspect(value);
    }

    void definir(size_type index, T&& value) {
        detach();
        storage_->values.at(index) = std::move(value);
        inspect(storage_->values[index]);
    }

    void reserve(size_type count) {
        if (count > capacity()) {
            detach();
            storage_->values.reserve(count);
        }
    }

    void resize(size_type count) {
        if (count != size()) {
            detach();
            storage_->values.resize(count);
            for (const auto& value : storage_->values) inspect(value);
        }
    }

    void resize(size_type count, const T& value) {
        if (count != size()) {
            detach();
            storage_->values.resize(count, value);
            inspect(value);
        }
    }

    void push_back(const T& value) {
        detach();
        storage_->values.push_back(value);
        inspect(value);
    }

    void push_back(T&& value) {
        detach();
        storage_->values.push_back(std::move(value));
        inspect(storage_->values.back());
    }

    template <typename... Args>
    void emplace_back(Args&&... args) {
        detach();
        storage_->values.emplace_back(std::forward<Args>(args)...);
        inspect(storage_->values.back());
    }

    const_iterator insert(const_iterator position, const T& value) {
        const size_type index = offsetOf(position);
        detach();
        storage_->values.insert(storage_->values.cbegin() + index, value);
        inspect(value);
        return storage_->values.cbegin() + index;
    }

    const_iterator insert(const_iterator position, T&& value) {
        const size_type index = offsetOf(position);
        detach();
        storage_->values.insert(storage_->values.cbegin() + index, std::move(value));
        inspect(storage_->values[index]);
        return storage_->values.cbegin() + index;
    }

    const_iterator erase(const_iterator position) {
        const size_type index = offsetOf(position);
        if (index >= size()) throw std::out_of_range("CowVector erase end iterator");
        detach();
        storage_->values.erase(storage_->values.cbegin() + index);
        return storage_->values.cbegin() + index;
    }

    const_iterator erase(const_iterator first, const_iterator last) {
        const size_type beginIndex = offsetOf(first);
        const size_type endIndex = offsetOf(last);
        if (endIndex < beginIndex) throw std::out_of_range("CowVector invalid erase range");
        detach();
        storage_->values.erase(storage_->values.cbegin() + beginIndex,
                               storage_->values.cbegin() + endIndex);
        return storage_->values.cbegin() + beginIndex;
    }

    void clear() {
        if (!empty()) {
            detach();
            storage_->values.clear();
            storage_->shareable = true;
        }
    }

    const void* identidadeArmazenamento() const noexcept { return storage_.get(); }
    long proprietariosArmazenamento() const noexcept { return storage_ ? storage_.use_count() : 0; }
};

template <typename Key, typename T, typename Compare = std::less<Key>>
class CowMap {
public:
    using value_type = typename std::map<Key, T, Compare>::value_type;
    using size_type = typename std::map<Key, T, Compare>::size_type;
    using const_iterator = typename std::map<Key, T, Compare>::const_iterator;

private:
    struct Storage {
        std::map<Key, T, Compare> values;
        bool shareable = true;
        Storage() = default;
        Storage(const Storage&) = default;
    };

    std::shared_ptr<Storage> storage_;

    static const Storage& emptyStorage() {
        static const Storage empty;
        return empty;
    }

    const Storage& data() const noexcept {
        return storage_ ? *storage_ : emptyStorage();
    }

    void detach() {
        if (!storage_) storage_ = std::make_shared<Storage>();
        else if (!storage_.unique()) storage_ = std::make_shared<Storage>(*storage_);
    }

    void inspect(const T& value) noexcept {
        if (!cow_detail::Shareability<T>::check(value)) storage_->shareable = false;
    }

public:
    CowMap() noexcept = default;

    CowMap(const CowMap& other) {
        if (!other.storage_ || other.storage_->shareable) storage_ = other.storage_;
        else storage_ = std::make_shared<Storage>(*other.storage_);
    }

    CowMap(CowMap&&) noexcept = default;

    CowMap& operator=(const CowMap& other) {
        if (this == &other) return *this;
        if (!other.storage_ || other.storage_->shareable) storage_ = other.storage_;
        else storage_ = std::make_shared<Storage>(*other.storage_);
        return *this;
    }

    CowMap& operator=(CowMap&&) noexcept = default;

    size_type size() const noexcept { return data().values.size(); }
    bool empty() const noexcept { return data().values.empty(); }
    bool podeCompartilhar() const noexcept { return !storage_ || storage_->shareable; }

    const_iterator begin() noexcept { return data().values.cbegin(); }
    const_iterator end() noexcept { return data().values.cend(); }
    const_iterator begin() const noexcept { return data().values.cbegin(); }
    const_iterator end() const noexcept { return data().values.cend(); }
    const_iterator cbegin() const noexcept { return data().values.cbegin(); }
    const_iterator cend() const noexcept { return data().values.cend(); }

    const_iterator find(const Key& key) noexcept { return data().values.find(key); }
    const_iterator find(const Key& key) const noexcept { return data().values.find(key); }
    size_type count(const Key& key) const { return data().values.count(key); }

    const T& at(const Key& key) const { return data().values.at(key); }
    const T& at(const Key& key) { return data().values.at(key); }

    T& operator[](const Key& key) {
        detach();
        storage_->shareable = false;
        return storage_->values[key];
    }

    T& definir(const Key& key, const T& value) {
        detach();
        T& slot = storage_->values[key];
        slot = value;
        inspect(slot);
        return slot;
    }

    T& definir(const Key& key, T&& value) {
        detach();
        T& slot = storage_->values[key];
        slot = std::move(value);
        inspect(slot);
        return slot;
    }

    T& definir(Key&& key, T&& value) {
        detach();
        T& slot = storage_->values[std::move(key)];
        slot = std::move(value);
        inspect(slot);
        return slot;
    }

    T& mutavel(const Key& key) {
        detach();
        storage_->shareable = false;
        return storage_->values.at(key);
    }

    std::pair<const_iterator, bool> insert(const value_type& value) {
        detach();
        auto result = storage_->values.insert(value);
        inspect(result.first->second);
        return {const_iterator(result.first), result.second};
    }

    template <typename... Args>
    std::pair<const_iterator, bool> emplace(Args&&... args) {
        detach();
        auto result = storage_->values.emplace(std::forward<Args>(args)...);
        inspect(result.first->second);
        return {const_iterator(result.first), result.second};
    }

    size_type erase(const Key& key) {
        if (!data().values.count(key)) return 0;
        detach();
        return storage_->values.erase(key);
    }

    void clear() {
        if (!empty()) {
            detach();
            storage_->values.clear();
            storage_->shareable = true;
        }
    }

    const void* identidadeArmazenamento() const noexcept { return storage_.get(); }
    long proprietariosArmazenamento() const noexcept { return storage_ ? storage_.use_count() : 0; }
};

} // namespace br

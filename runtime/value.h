// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 kivitas
// Licensed under the GNU GPL v3 or later; see the LICENSE file.
#ifndef KIV_RUNTIME_VALUE_H
#define KIV_RUNTIME_VALUE_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace kiv {

enum class Kind : uint8_t { String, List };

// Base of every garbage-collected object. Objects form an intrusive list
// owned by the Heap.
struct Object {
    Object* next = nullptr;
    size_t bytes = 0;     // accounted size, used for GC pacing
    bool marked = false;  // set during the mark phase
    const Kind kind;
    explicit Object(Kind k) : kind(k) {}
    virtual ~Object() = default;
};

enum class Tag : uint8_t { Int, Str, List };

// A runtime value: an unboxed 64-bit integer, or a reference to a heap object.
struct Value {
    Tag tag;
    union {
        int64_t i;
        Object* obj;
    };

    static Value Int(int64_t v) {
        Value r{};
        r.tag = Tag::Int;
        r.i = v;
        return r;
    }

    static Value Str(Object* s) {
        Value r{};
        r.tag = Tag::Str;
        r.obj = s;
        return r;
    }

    static Value List(Object* l) {
        Value r{};
        r.tag = Tag::List;
        r.obj = l;
        return r;
    }

    inline const std::string& as_string() const;
    inline const struct ListObject* as_list() const;
    inline struct ListObject* as_list_mut() const;
};

struct StringObject final : Object {
    std::string data;

    explicit StringObject(std::string s) : Object(Kind::String), data(std::move(s)) {
        bytes = sizeof(*this) + data.size();
    }
};

// A fixed-length sequence of values. Its items are GC references, which is
// why the collector has to trace into it.
struct ListObject final : Object {
    std::vector<Value> items;

    ListObject(const Value* first, size_t n) : Object(Kind::List), items(first, first + n) {
        bytes = sizeof(*this) + n * sizeof(Value);
    }
    ListObject(size_t n, const Value& fill) : Object(Kind::List), items(n, fill) {
        bytes = sizeof(*this) + n * sizeof(Value);
    }
};

inline const std::string& Value::as_string() const {
    return static_cast<const StringObject*>(obj)->data;
}

inline const ListObject* Value::as_list() const {
    return static_cast<const ListObject*>(obj);
}

inline ListObject* Value::as_list_mut() const {
    return static_cast<ListObject*>(obj);
}

} // namespace kiv

#endif // KIV_RUNTIME_VALUE_H

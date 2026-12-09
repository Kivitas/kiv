// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 kivitas
// Licensed under the GNU GPL v3 or later; see the LICENSE file.
#include "heap.h"

#include <algorithm>
#include <utility>

namespace kiv {

Heap::Heap(size_t initial_threshold_bytes, bool stress)
    : threshold_(initial_threshold_bytes),
      initial_threshold_(initial_threshold_bytes),
      stress_(stress) {}

Heap::~Heap() {
    while (objects_ != nullptr) {
        Object* next = objects_->next;
        delete objects_;
        objects_ = next;
    }
}

void Heap::link(Object* obj) {
    obj->next = objects_;
    objects_ = obj;
    bytes_ += obj->bytes;
}

StringObject* Heap::new_string(std::string s) {
    // Collect first: the new object is not yet reachable from any root.
    if (stress_ || bytes_ >= threshold_) {
        collect();
    }
    auto* obj = new StringObject(std::move(s));
    link(obj);
    return obj;
}

ListObject* Heap::new_list(const Value* items, size_t n) {
    if (stress_ || bytes_ >= threshold_) {
        collect();
    }
    auto* obj = new ListObject(items, n);
    link(obj);
    return obj;
}

ListObject* Heap::new_repeated(const Value& fill, size_t n) {
    if (stress_ || bytes_ >= threshold_) {
        collect();
    }
    auto* obj = new ListObject(n, fill);
    link(obj);
    return obj;
}

void Heap::sweep() {
    Object** link = &objects_;
    while (*link != nullptr) {
        Object* obj = *link;
        if (obj->marked) {
            obj->marked = false;
            link = &obj->next;
        } else {
            *link = obj->next;
            bytes_ -= obj->bytes;
            stats_.freed++;
            delete obj;
        }
    }
}

void Heap::collect() {
    // Explicit worklist rather than recursion, so deep nesting cannot overflow the C stack.
    std::vector<Object*> gray;
    auto shade = [&gray](const Value& v) {
        if (v.tag == Tag::Int || v.obj == nullptr || v.obj->marked) {
            return;
        }
        v.obj->marked = true;
        gray.push_back(v.obj);
    };

    if (roots_ != nullptr) {
        for (const Value& v : *roots_) {
            shade(v);
        }
    }
    while (!gray.empty()) {
        Object* obj = gray.back();
        gray.pop_back();
        if (obj->kind == Kind::List) {
            for (const Value& item : static_cast<ListObject*>(obj)->items) {
                shade(item);
            }
        }
        // Strings hold no references.
    }

    sweep();
    stats_.collections++;
    stats_.live_bytes = bytes_;
    // Next collection after the heap doubles, but never below the initial threshold.
    threshold_ = std::max(initial_threshold_, bytes_ * 2);
}

} // namespace kiv

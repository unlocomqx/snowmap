#pragma once
#include <objc/runtime.h>

#include <utility>
#include <vector>

namespace snowmap::mac {

struct Swizzle {
  SEL sel;
  IMP hook;
  std::vector<std::pair<Class, IMP>> origs;

  bool install(Class cls) {
    if (!cls) return false;
    Method m = class_getInstanceMethod(cls, sel);
    if (!m) return false;
    IMP cur = method_getImplementation(m);
    if (cur == hook) return true;
    for (auto& entry : origs)
      if (entry.first == cls) return true;
    if (!class_addMethod(cls, sel, hook, method_getTypeEncoding(m))) method_setImplementation(m, hook);
    origs.push_back({cls, cur});
    return true;
  }

  template <class Fn>
  Fn original(void* self) const {
    for (Class c = object_getClass((__bridge id)self); c; c = class_getSuperclass(c))
      for (auto& entry : origs)
        if (entry.first == c) return reinterpret_cast<Fn>(entry.second);
    return nullptr;
  }
};

}  // namespace snowmap::mac

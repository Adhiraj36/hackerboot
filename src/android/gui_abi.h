// gui_abi.h - the few private Android C++ APIs hackerboot calls, declared by hand.
//
// Why this file exists
// --------------------
// The stock boot animation draws through libgui (SurfaceComposerClient),
// which is not part of the public NDK. Instead of compiling a whole ROM, we
// declare only the functions we use, with exactly the same names and
// parameter types as crDroid 13.0 (Android 13) - see
// frameworks/native/libs/gui/include/gui/SurfaceComposerClient.h on the
// crdroidandroid "13.0" branch. The C++ compiler turns these into the same
// "mangled" symbol names that the phone's libgui.so exports, so:
//   * at build time, the linker checks every symbol exists in the libgui.so
//     copied from the phone (a typo or wrong type = build failure);
//   * at run time, the program first verifies the phone's libraries are the
//     very same files it was built against (see lib_guard in main.cpp).
//
// Layout rules we rely on (checked against the crDroid 13.0 sources):
//   * android::sp<T> is one pointer and has a non-trivial destructor, so it
//     is returned through memory (x8 register on arm64). Our sp mirrors that.
//     We never release references: these objects live until the process exits.
//   * String8 is exactly one `const char*`.
//   * ui::DisplayMode starts with { int32 id; int32 width; int32 height; ... }.
//   * ui::LayerStack is { uint32_t id; }.
//   * Objects we cannot size exactly (Transaction, LayerMetadata) get generous
//     storage; their real constructors initialise the part they use.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace android {

typedef int32_t status_t;

template <typename T>
class sp {
 public:
  sp() : m_ptr(nullptr) {}
  sp(const sp& o) : m_ptr(o.m_ptr) {}
  ~sp() {}  // deliberately does not drop the reference (see above)
  T* get() const { return m_ptr; }

 private:
  T* m_ptr;
};

class IBinder;
class Surface;

class String8 {
 public:
  explicit String8(const char* o);
  ~String8();

 private:
  const char* mString;
};

// LayerMetadata is passed BY VALUE to createSurface. On this ROM libgui exports
// its constructors but not a standalone destructor (checked with llvm-nm on
// the phone's libgui.so), so we declare no destructor: the empty metadata we
// pass is simply never destroyed. That is harmless - an empty (or moved-from)
// map owns no memory. On arm64 a by-value argument this large is passed as a
// pointer to caller-owned memory whether or not the type has a destructor
// (AAPCS64 rule B.4 / Itanium C++ ABI), so the call is identical either way.
struct LayerMetadata {
  LayerMetadata();
  alignas(16) unsigned char storage[256];  // real object: 48 bytes
};

namespace ui {
struct LayerStack {
  uint32_t id;
};
struct DisplayMode {
  int32_t id;
  int32_t width;   // ui::Size resolution.width
  int32_t height;  // ui::Size resolution.height
  unsigned char rest[500];  // the rest of the real struct (~60 bytes), never read
};
}  // namespace ui

class SurfaceControl {
 public:
  sp<Surface> getSurface();
};

class SurfaceComposerClient {
 public:
  static sp<SurfaceComposerClient> getDefault();
  static sp<IBinder> getInternalDisplayToken();
  static status_t getActiveDisplayMode(const sp<IBinder>& display, ui::DisplayMode* mode);

  sp<SurfaceControl> createSurface(const String8& name, uint32_t w, uint32_t h, int32_t format,
                                   uint32_t flags, const sp<IBinder>& parentHandle,
                                   LayerMetadata metadata, uint32_t* outTransformHint);

  class Transaction {
   public:
    Transaction();
    // No destructor declared on purpose: the real one is inline-only in
    // Android 13, and we keep the single Transaction alive forever.
    Transaction& setLayer(const sp<SurfaceControl>& sc, int32_t z);
    Transaction& setLayerStack(const sp<SurfaceControl>& sc, ui::LayerStack stack);
    status_t apply(bool synchronous, bool oneWay);

    alignas(16) unsigned char storage[16384];  // real object: well under 2 KiB
  };
};

class ProcessState {
 public:
  static sp<ProcessState> self();
  void startThreadPool();
};

// Constants from the same headers.
constexpr int32_t PIXEL_FORMAT_RGB_565 = 4;  // ui/PixelFormat.h (what the stock animation uses)
constexpr int32_t kBootAnimLayer = 0x40000000;  // stock BootAnimation.cpp: on top of everything

}  // namespace android

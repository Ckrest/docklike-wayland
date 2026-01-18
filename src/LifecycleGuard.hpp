/*
 * LifecycleGuard - Object lifecycle tracking for crash resilience
 *
 * Provides a mixin class that tracks object validity state through
 * destruction. Used to detect and skip callbacks on destroyed objects,
 * preventing use-after-free crashes from delayed Wayland events.
 *
 * Usage:
 *   class MyClass : public LifecycleGuard { ... };
 *
 *   MyClass::~MyClass() {
 *       markDestroying();
 *       // ... cleanup code ...
 *       markDestroyed();
 *   }
 *
 *   // In callbacks:
 *   if (!obj->isValid()) return;
 */

#ifndef LIFECYCLE_GUARD_HPP
#define LIFECYCLE_GUARD_HPP

#include <cstdint>

// Magic numbers for lifecycle state tracking
constexpr uint32_t LIFECYCLE_VALID = 0xCAFEBABE;
constexpr uint32_t LIFECYCLE_DESTROYING = 0xDEADBEEF;
constexpr uint32_t LIFECYCLE_DESTROYED = 0x00000000;

class LifecycleGuard {
public:
	LifecycleGuard() : mLifecycleState(LIFECYCLE_VALID) {}

	void markDestroying() { mLifecycleState = LIFECYCLE_DESTROYING; }
	void markDestroyed() { mLifecycleState = LIFECYCLE_DESTROYED; }

	bool isValid() const { return mLifecycleState == LIFECYCLE_VALID; }
	bool isDestroying() const { return mLifecycleState == LIFECYCLE_DESTROYING; }

protected:
	uint32_t mLifecycleState;
};

#endif // LIFECYCLE_GUARD_HPP

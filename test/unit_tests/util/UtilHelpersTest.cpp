/*
 * MoreXournal
 *
 * This file is part of the Xournal UnitTests
 *
 * @license GNU GPLv2 or later
 */

#include <memory>

#include <gtest/gtest.h>

#include "util/DispatchPool.h"
#include "util/move_only_function.h"

namespace {
class StubListener: public xoj::util::Listener<StubListener> {
public:
    void deleteOn(int v) { lastValue = v; }
    int lastValue = 0;
};
}  // namespace

TEST(UtilHelpers, dispatchAndClearEmptiesPool) {
    auto pool = std::make_shared<xoj::util::DispatchPool<StubListener>>();
    StubListener listener;
    listener.registerToPool(pool);
    ASSERT_FALSE(pool->empty());

    pool->dispatchAndClear(42);
    EXPECT_EQ(listener.lastValue, 42);
    EXPECT_TRUE(pool->empty());
}

TEST(UtilHelpers, moveOnlyFunctionNonVoidReturn) {
    auto ptr = std::make_unique<int>(7);
    xoj::util::move_only_function<int(int)> fn = [p = std::move(ptr)](int x) { return *p + x; };
    ASSERT_TRUE(static_cast<bool>(fn));
    EXPECT_EQ(fn(5), 12);
}

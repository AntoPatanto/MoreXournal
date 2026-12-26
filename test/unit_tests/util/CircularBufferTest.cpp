/*
 * MoreXournal
 *
 * Unit tests for CircularBuffer
 *
 * @license GNU GPLv2 or later
 */

#include <gtest/gtest.h>

#include "util/CircularBuffer.h"

TEST(CircularBufferTest, frontIsNewest) {
    CircularBuffer<int> buf(4);
    buf.push_front(1);
    buf.push_front(2);
    buf.push_front(3);
    buf.push_front(4);

    EXPECT_EQ(buf.front(), 4);

    buf.push_front(5);
    EXPECT_EQ(buf.front(), 5);

    buf.push_front(6);
    EXPECT_EQ(buf.front(), 6);
}

TEST(CircularBufferTest, lengthOneReturnsSameElement) {
    CircularBuffer<int> buf(1);
    buf.push_front(42);
    EXPECT_EQ(buf.front(), 42);
}

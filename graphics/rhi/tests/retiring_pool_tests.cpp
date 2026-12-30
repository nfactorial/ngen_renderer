// Spec: rhi-handles. Behaviour changes go through it.
#include <ngen/rhi/retiring_pool.h>

#include <gtest/gtest.h>

#include <utility>

using namespace ngen::rhi;

namespace
{
    using TestHandle = Handle<struct RetiringTestTag>;

    // Counts how many instances are alive, to show when a kept value is destroyed.
    struct Counted
    {
        explicit Counted(int &alive) : alive_(&alive)
        {
            ++*alive_;
        }
        Counted(Counted &&other) noexcept : alive_(std::exchange(other.alive_, nullptr))
        {
        }
        Counted &operator=(Counted &&other) noexcept
        {
            if (this != &other)
            {
                release();
                alive_ = std::exchange(other.alive_, nullptr);
            }
            return *this;
        }
        Counted(const Counted &) = delete;
        Counted &operator=(const Counted &) = delete;
        ~Counted()
        {
            release();
        }

    private:
        void release()
        {
            if (alive_ != nullptr)
            {
                --*alive_;
                alive_ = nullptr;
            }
        }

        int *alive_;
    };

    using IntPool = RetiringPool<RetiringTestTag, int>;
    using CountedPool = RetiringPool<RetiringTestTag, Counted>;
} // namespace

TEST(RetiringPool, RetireThenFreeFinishedReleasesInFrameOrder)
{
    IntPool pool;
    const TestHandle a = pool.insert(1);
    const TestHandle b = pool.insert(2);
    pool.retire(a, 1);
    pool.retire(b, 2);
    EXPECT_EQ(pool.live(), 0u);
    EXPECT_EQ(pool.retired(), 2u);

    pool.freeFinished(1);
    EXPECT_EQ(pool.retired(), 1u);
    pool.freeFinished(2);
    EXPECT_EQ(pool.retired(), 0u);
}

TEST(RetiringPool, RetiredHandleIsStaleFromRetireOn)
{
    IntPool pool;
    const TestHandle a = pool.insert(7);
    ASSERT_NE(pool.get(a), nullptr);
    EXPECT_EQ(*pool.get(a), 7);
    pool.retire(a, 5);
    EXPECT_EQ(pool.get(a), nullptr);
}

TEST(RetiringPool, RetireOfNullOrStaleHandleIsIgnored)
{
    IntPool pool;
    const TestHandle a = pool.insert(1);
    pool.retire(TestHandle{}, 1);
    pool.retire(a, 1);
    pool.retire(a, 2);
    EXPECT_EQ(pool.retired(), 1u);
    EXPECT_EQ(pool.live(), 0u);
}

TEST(RetiringPool, RetiredValueIsDestroyedOnlyByFreeFinishedClearOrDestructor)
{
    int alive = 0;
    {
        CountedPool pool;
        const TestHandle a = pool.insert(Counted(alive));
        const TestHandle b = pool.insert(Counted(alive));
        const TestHandle c = pool.insert(Counted(alive));
        EXPECT_EQ(alive, 3);

        pool.retire(a, 3);
        EXPECT_EQ(alive, 3);
        pool.freeFinished(2);
        EXPECT_EQ(alive, 3);
        pool.freeFinished(3);
        EXPECT_EQ(alive, 2);

        pool.retire(b, 4);
        pool.clear();
        EXPECT_EQ(alive, 0);
        EXPECT_EQ(pool.live(), 0u);
        EXPECT_EQ(pool.retired(), 0u);
        EXPECT_EQ(pool.get(c), nullptr);

        const TestHandle d = pool.insert(Counted(alive));
        pool.retire(d, 9);
        pool.insert(Counted(alive));
        EXPECT_EQ(alive, 2);
    }
    EXPECT_EQ(alive, 0);
}

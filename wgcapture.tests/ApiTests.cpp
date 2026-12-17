#include <windows.h>
#include <CppUnitTest.h>

#include <atomic>
#include <thread>
#include <vector>

#include "wgcapture.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace wgcapture_tests
{
    TEST_CLASS(ApiTests)
    {
    public:
        TEST_METHOD(GetVersion_ReturnsHeaderVersion)
        {
            Assert::AreEqual(static_cast<unsigned long>(WGC_API_VERSION),
                             static_cast<unsigned long>(WGC_GetVersion()));
        }

        TEST_METHOD(IsSupported_ReturnsTrueOnThisMachine)
        {
            Assert::IsTrue(WGC_IsSupported() != FALSE);
        }

        TEST_METHOD(WarmUp_SucceedsAndIsFastWhenRepeated)
        {
            Assert::AreEqual(static_cast<unsigned long>(WGC_STATUS_OK), static_cast<unsigned long>(WGC_WarmUp()));
            const ULONGLONG start = GetTickCount64();
            for (int i = 0; i < 10; ++i)
                Assert::AreEqual(static_cast<unsigned long>(WGC_STATUS_OK), static_cast<unsigned long>(WGC_WarmUp()));
            Assert::IsTrue(GetTickCount64() - start < 200, L"2 回目以降はすぐ戻る");
        }

        TEST_METHOD(WarmUp_ConcurrentCallsSucceed)
        {
            std::atomic<int> failures{0};
            std::vector<std::thread> threads;
            for (int i = 0; i < 8; ++i)
                threads.emplace_back([&] {
                    if (WGC_WarmUp() != WGC_STATUS_OK)
                        ++failures;
                });
            for (auto& t : threads)
                t.join();
            Assert::AreEqual(0, failures.load());
        }
    };
}

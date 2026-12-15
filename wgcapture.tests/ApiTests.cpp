#include <windows.h>
#include <CppUnitTest.h>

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
    };
}

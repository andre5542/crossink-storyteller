add_executable(ClippingQuoteLocatorTest ClippingQuoteLocatorTest.cpp ${REPO_ROOT}/lib/Utf8/Utf8.cpp)
target_link_libraries(ClippingQuoteLocatorTest PRIVATE crosspoint_test_common GTest::gtest_main)
target_include_directories(ClippingQuoteLocatorTest PRIVATE ${REPO_ROOT}/src ${REPO_ROOT}/lib/Utf8)
gtest_discover_tests(ClippingQuoteLocatorTest)

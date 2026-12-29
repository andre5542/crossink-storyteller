add_executable(ServerCertificateTest ServerCertificateTest.cpp ${REPO_ROOT}/lib/KOReaderSync/ServerCertificate.cpp)
# BEFORE: the stubs stand in for the SDK, storage, clock and credential store.
target_include_directories(ServerCertificateTest BEFORE PRIVATE stubs ${REPO_ROOT}/freeink-sdk/libs/network/SecureNet/include)
target_link_libraries(ServerCertificateTest PRIVATE crosspoint_test_common GTest::gtest_main)
gtest_discover_tests(ServerCertificateTest)

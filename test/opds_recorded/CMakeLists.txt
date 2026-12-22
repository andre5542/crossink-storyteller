# Real catalog responses saved by scripts/capture_opds_fixtures.py, run
# through the same parsers the browser uses, fed in network-sized chunks.
add_executable(OpdsRecordedTest
  OpdsRecordedTest.cpp
  ${REPO_ROOT}/lib/OpdsParser/OpenSearchDescParser.cpp
  ${REPO_ROOT}/lib/OpdsParser/OpdsAuthChallenge.cpp
  ${REPO_ROOT}/src/util/UrlUtils.cpp
  ${REPO_ROOT}/lib/OpdsParser/OpdsSearchTemplate.cpp
  ${REPO_ROOT}/lib/OpdsParser/OpdsJsonParser.cpp
  ${REPO_ROOT}/lib/OpdsParser/OpdsFeedParser.cpp
  ${REPO_ROOT}/freeink-sdk/libs/network/JsonSax/src/StreamingJsonParser.cpp
  ${REPO_ROOT}/lib/OpdsParser/OpdsParser.cpp
  ${REPO_ROOT}/lib/expat/xmlparse.c
  ${REPO_ROOT}/lib/expat/xmlrole.c
  ${REPO_ROOT}/lib/expat/xmltok.c
)

target_include_directories(OpdsRecordedTest PRIVATE
  ${REPO_ROOT}/test/opds_parser/stubs
  ${REPO_ROOT}/src
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/freeink-sdk/libs/network/JsonSax/include
  ${REPO_ROOT}/lib/OpdsParser
  ${REPO_ROOT}/lib/XmlParserUtils
  ${REPO_ROOT}/lib/expat
)

target_compile_definitions(OpdsRecordedTest PRIVATE
  XML_CONTEXT_BYTES=0 XML_GE=0
  OPDS_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")

target_link_libraries(OpdsRecordedTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(OpdsRecordedTest)

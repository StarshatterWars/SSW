cmake_minimum_required(VERSION 3.24)
project(FractalEconomy VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_library(ssw_economy src/timelines.cpp src/persistence.cpp src/universe.cpp src/economy.cpp src/external_trade.cpp src/authority_handoff.cpp src/game_bridge.cpp)
target_include_directories(ssw_economy PUBLIC include)
target_include_directories(ssw_economy SYSTEM PUBLIC third_party)
if(MSVC)
  target_compile_options(ssw_economy PRIVATE /W4 /WX /permissive-)
else()
  target_compile_options(ssw_economy PRIVATE -Wall -Wextra -Werror -Wpedantic)
endif()
add_executable(FractalEconomy src/main.cpp)
target_link_libraries(FractalEconomy PRIVATE ssw_economy)
add_executable(FractalEconomyTestService src/main.cpp)
target_compile_definitions(FractalEconomyTestService PRIVATE SSW_ECONOMY_TEST_SERVICE=1)
target_link_libraries(FractalEconomyTestService PRIVATE ssw_economy)
if(WIN32)
  target_link_libraries(FractalEconomy PRIVATE ws2_32 bcrypt)
  target_link_libraries(FractalEconomyTestService PRIVATE ws2_32 bcrypt)
endif()
add_executable(EconomyTests tests/economy_tests.cpp)
target_link_libraries(EconomyTests PRIVATE ssw_economy)
enable_testing()
set(ECONOMY_TEST_DATA "${CMAKE_CURRENT_SOURCE_DIR}/../Content/GameData")
set(ECONOMY_TEST_REFERENCE "${CMAKE_CURRENT_BINARY_DIR}/Testing/NativeEconomyReference-$<CONFIG>.json")
add_executable(PersistentSimulation tests/persistent_sim.cpp)
target_link_libraries(PersistentSimulation PRIVATE ssw_economy)
add_test(NAME PersistentSimulation COMMAND PersistentSimulation "${ECONOMY_TEST_DATA}")
add_test(NAME NativeEconomyReference
  COMMAND EconomyTests "${ECONOMY_TEST_DATA}" --write-reference "${ECONOMY_TEST_REFERENCE}")
set(ECONOMY_TEST_RESTART "${CMAKE_CURRENT_BINARY_DIR}/Testing/NativeEconomyRestart-$<CONFIG>.json")
add_test(NAME NativeEconomyRestartCheckpoint
  COMMAND EconomyTests "${ECONOMY_TEST_DATA}" --write-restart "${ECONOMY_TEST_RESTART}")
add_test(NAME NativeEconomy
  COMMAND EconomyTests "${ECONOMY_TEST_DATA}" --compare-reference "${ECONOMY_TEST_REFERENCE}" "${ECONOMY_TEST_RESTART}")
add_test(NAME NativeEconomyReferenceCleanup
  COMMAND "${CMAKE_COMMAND}" -E rm -f "${ECONOMY_TEST_REFERENCE}" "${ECONOMY_TEST_REFERENCE}.bak"
    "${ECONOMY_TEST_RESTART}" "${ECONOMY_TEST_RESTART}.bak")
set_tests_properties(NativeEconomyReference NativeEconomyRestartCheckpoint PROPERTIES FIXTURES_SETUP NativeEconomyCheckpoint)
set_tests_properties(NativeEconomy PROPERTIES FIXTURES_REQUIRED NativeEconomyCheckpoint)
set_tests_properties(NativeEconomyReferenceCleanup PROPERTIES FIXTURES_CLEANUP NativeEconomyCheckpoint TIMEOUT 15 RUN_SERIAL TRUE)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_test(NAME EconomyServiceLifecycle COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/service_tests.py" "$<TARGET_FILE:FractalEconomyTestService>" "${CMAKE_CURRENT_SOURCE_DIR}/../Content/GameData")
set_tests_properties(NativeEconomyReference PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE)
set_tests_properties(NativeEconomyRestartCheckpoint NativeEconomy EconomyServiceLifecycle PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE)

if(MSVC)
  target_compile_options(FractalEconomy PRIVATE /W4 /WX /permissive-)
  target_compile_options(FractalEconomyTestService PRIVATE /W4 /WX /permissive-)
  target_compile_options(EconomyTests PRIVATE /W4 /WX /permissive-)
else()
  target_compile_options(FractalEconomy PRIVATE -Wall -Wextra -Werror -Wpedantic)
  target_compile_options(FractalEconomyTestService PRIVATE -Wall -Wextra -Werror -Wpedantic)
  target_compile_options(EconomyTests PRIVATE -Wall -Wextra -Werror -Wpedantic)
endif()

add_executable(EconomyBridgeTests tests/game_bridge_tests.cpp)
target_link_libraries(EconomyBridgeTests PRIVATE ssw_economy)
if(MSVC)
  target_compile_options(EconomyBridgeTests PRIVATE /W4 /WX /permissive-)
else()
  target_compile_options(EconomyBridgeTests PRIVATE -Wall -Wextra -Werror -Wpedantic)
endif()

add_executable(PredictionTests tests/prediction_tests.cpp)
add_test(NAME PredictionTests COMMAND PredictionTests)
set(CAMPAIGN_FIXTURE "${CMAKE_CURRENT_SOURCE_DIR}/../Saved/Automation/EconomyWireFixture.json")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND EXISTS "${CAMPAIGN_FIXTURE}")
  foreach(test IN ITEMS regional_workers persistence universe_tests)
    add_test(NAME ${test} COMMAND "${Python3_EXECUTABLE}" -B
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/${test}.py"
      "$<TARGET_FILE:FractalEconomy>" "${ECONOMY_TEST_DATA}" "${CAMPAIGN_FIXTURE}")
    set_tests_properties(${test} PROPERTIES RUN_SERIAL TRUE TIMEOUT 300)
  endforeach()
  add_test(NAME CampaignSessions COMMAND "${Python3_EXECUTABLE}" -B
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/campaign_sessions.py"
    "$<TARGET_FILE:FractalEconomyTestService>" "${ECONOMY_TEST_DATA}" "${CAMPAIGN_FIXTURE}")
  add_test(NAME CampaignBrowser COMMAND "${Python3_EXECUTABLE}" -B
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/campaign_browser.py"
    "$<TARGET_FILE:FractalEconomyTestService>" "${ECONOMY_TEST_DATA}" "${CAMPAIGN_FIXTURE}")
  add_test(NAME CampaignSorties COMMAND "${Python3_EXECUTABLE}" -B
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/campaign_sorties.py"
    "$<TARGET_FILE:FractalEconomyTestService>" "${ECONOMY_TEST_DATA}" "${CAMPAIGN_FIXTURE}")
  set_tests_properties(CampaignSessions CampaignBrowser CampaignSorties PROPERTIES RUN_SERIAL TRUE TIMEOUT 180)
endif()

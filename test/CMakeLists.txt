
include_directories(${BANDIT_INCLUDE_DIR})

if(VOXELLANCER_BUILD_CLIENT)
    set(TEST_MAIN ${CMAKE_CURRENT_SOURCE_DIR}/main.cpp
                  ${CMAKE_CURRENT_SOURCE_DIR}/bandit_extension/vec3helper.cpp)
    include(maketest.cmake)

    if(${OPTION_CREATE_SUB_TEST})
        add_subdirectory(ai)
        add_subdirectory(geometry)
        add_subdirectory(worldtree)
        add_subdirectory(damageforwarder)
        add_subdirectory(property)
        add_subdirectory(voxelcluster)
        add_subdirectory(voxeltree)
        add_subdirectory(collision)
        add_subdirectory(directoryreader)
        add_subdirectory(loader)
        add_subdirectory(worldobject)
        add_subdirectory(worldtransform)
        add_subdirectory(splitting)
        add_subdirectory(scripting)
        add_subdirectory(statemachine)
        add_subdirectory(threading)
    endif()

    file(GLOB_RECURSE ALL_TEST_FILES
        "*/*.cpp"
    )
    # The network code the tests need, unless the engine sources already hold it.
    set(TCP_SOURCES "")
    foreach(network_source server/tcpserver.cpp client/tcpclient.cpp client/inputpredictor.cpp client/predictedmotion.cpp client/snapshotinterpolator.cpp)
        if(NOT "${SRC_DIR}/${network_source}" IN_LIST SRC_FILES_EXCEPT_MAIN)
            list(APPEND TCP_SOURCES "${SRC_DIR}/${network_source}")
        endif()
    endforeach()
    list(APPEND ALL_TEST_FILES ${TCP_SOURCES})

    make_test(all_tests ${ALL_TEST_FILES})

    # The same tests in three smaller executables that can be built and run on their own:
    #   client_tests           rendering-side code: client networking, UI, input, display
    #   campaign_server_tests  the conquest campaign: map, session, economy, commands, host and lobby
    #   combat_server_tests    the combat instance: combat runner, arena, server, simulation, AI
    # all_tests still holds everything, including the engine basics that are in none of the three.
    file(GLOB CLIENT_TEST_FILES "client/*.cpp" "ui/*.cpp" "ui-scripts/*.cpp")
    file(GLOB CAMPAIGN_TEST_FILES "campaign/*.cpp")
    file(GLOB COMBAT_TEST_FILES "combat/*.cpp" "server/*.cpp" "simulation/*.cpp" "ai/*.cpp" "collision/*.cpp")
    make_test(client_tests ${CLIENT_TEST_FILES} ${TCP_SOURCES})
    make_test(campaign_server_tests ${CAMPAIGN_TEST_FILES} ${TCP_SOURCES})
    make_test(combat_server_tests ${COMBAT_TEST_FILES} ${TCP_SOURCES})

    add_executable(menu_tests
        ${CMAKE_CURRENT_SOURCE_DIR}/main.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/ui/testmainmenustate.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/ui/testcontactmarker.cpp
    )
    target_include_directories(menu_tests PRIVATE ${SRC_DIR})
    target_link_libraries(menu_tests PRIVATE glm::glm)
    set_target_properties(menu_tests PROPERTIES FOLDER "UnitTest")
endif()

add_executable(protocol_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/main.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/protocol/testserverprotocol.cpp
)
target_link_libraries(protocol_tests
    PRIVATE voxellancer-protocol
)
set_target_properties(protocol_tests
    PROPERTIES
    FOLDER "UnitTest"
)

if(VOXELLANCER_BUILD_SERVER)
    add_executable(server_tests
        ${CMAKE_CURRENT_SOURCE_DIR}/main.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/server/testtcpserver.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/ai/testfighttask.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/ai/testflightplane.cpp
    )
    target_link_libraries(server_tests
        PRIVATE voxellancer-server-core
    )
    set_target_properties(server_tests
        PROPERTIES
        FOLDER "UnitTest"
    )
endif()

cmake_minimum_required(VERSION 3.14)
project(sony-ldac-engine LANGUAGES C CXX)

set(_LIBLDAC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/libldac")
set(_BTSTACK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/btstack")

if(NOT EXISTS "${_LIBLDAC_DIR}/src/ldacBT.c")
    message(STATUS "third_party/libldac not found — skipping sony-ldac-engine targets.")
    return()
endif()

add_library(ldacBT_static STATIC
    "${_LIBLDAC_DIR}/src/ldaclib.c"
    "${_LIBLDAC_DIR}/src/ldacBT.c"
    "${_LIBLDAC_DIR}/abr/src/ldacBT_abr.c"
)
set_target_properties(ldacBT_static PROPERTIES
    C_STANDARD 99
    C_STANDARD_REQUIRED ON
)
target_include_directories(ldacBT_static
    PUBLIC
        "${_LIBLDAC_DIR}/inc"
        "${_LIBLDAC_DIR}/abr/inc"
    PRIVATE
        "${_LIBLDAC_DIR}/src"
)
if(MSVC)
    target_compile_options(ldacBT_static PRIVATE /W0 "/FI${CMAKE_CURRENT_SOURCE_DIR}/msvc_compat/ldac_msvc_compat.h")
    target_include_directories(ldacBT_static PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/msvc_compat")
    target_compile_definitions(ldacBT_static PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(ldacBT_static PRIVATE -w)
    target_link_libraries(ldacBT_static PUBLIC m)
endif()

if(WIN32 AND SONY_ENABLE_NATIVE_LDAC_ENGINE AND EXISTS "${_BTSTACK_DIR}/src/hci.c")
    add_library(btstack_classic_winusb STATIC
        "${_BTSTACK_DIR}/src/ad_parser.c"
        "${_BTSTACK_DIR}/src/btstack_crypto.c"
        "${_BTSTACK_DIR}/src/btstack_linked_list.c"
        "${_BTSTACK_DIR}/src/btstack_linked_queue.c"
        "${_BTSTACK_DIR}/src/btstack_memory.c"
        "${_BTSTACK_DIR}/src/btstack_memory_pool.c"
        "${_BTSTACK_DIR}/src/btstack_ring_buffer.c"
        "${_BTSTACK_DIR}/src/btstack_run_loop.c"
        "${_BTSTACK_DIR}/src/btstack_run_loop_base.c"
        "${_BTSTACK_DIR}/src/btstack_tlv.c"
        "${_BTSTACK_DIR}/src/btstack_util.c"
        "${_BTSTACK_DIR}/src/hci.c"
        "${_BTSTACK_DIR}/src/hci_cmd.c"
        "${_BTSTACK_DIR}/src/hci_dump.c"
        "${_BTSTACK_DIR}/src/hci_event.c"
        "${_BTSTACK_DIR}/src/hci_event_builder.c"
        "${_BTSTACK_DIR}/src/l2cap.c"
        "${_BTSTACK_DIR}/src/l2cap_signaling.c"
        "${_BTSTACK_DIR}/src/classic/a2dp.c"
        "${_BTSTACK_DIR}/src/classic/a2dp_source.c"
        "${_BTSTACK_DIR}/src/classic/avdtp.c"
        "${_BTSTACK_DIR}/src/classic/avdtp_acceptor.c"
        "${_BTSTACK_DIR}/src/classic/avdtp_initiator.c"
        "${_BTSTACK_DIR}/src/classic/avdtp_source.c"
        "${_BTSTACK_DIR}/src/classic/avdtp_util.c"
        "${_BTSTACK_DIR}/src/classic/avrcp.c"
        "${_BTSTACK_DIR}/src/classic/avrcp_controller.c"
        "${_BTSTACK_DIR}/src/classic/avrcp_target.c"
        "${_BTSTACK_DIR}/src/classic/btstack_link_key_db_memory.c"
        "${_BTSTACK_DIR}/src/classic/btstack_link_key_db_tlv.c"
        "${_BTSTACK_DIR}/src/classic/btstack_sbc_encoder_bluedroid.c"
        "${_BTSTACK_DIR}/src/classic/device_id_server.c"
        "${_BTSTACK_DIR}/src/classic/rfcomm.c"
        "${_BTSTACK_DIR}/src/classic/sdp_client.c"
        "${_BTSTACK_DIR}/src/classic/sdp_client_rfcomm.c"
        "${_BTSTACK_DIR}/src/classic/sdp_server.c"
        "${_BTSTACK_DIR}/src/classic/sdp_util.c"
        "${_BTSTACK_DIR}/3rd-party/bluedroid/encoder/srce/sbc_analysis.c"
        "${_BTSTACK_DIR}/3rd-party/bluedroid/encoder/srce/sbc_dct.c"
        "${_BTSTACK_DIR}/3rd-party/bluedroid/encoder/srce/sbc_dct_coeffs.c"
        "${_BTSTACK_DIR}/3rd-party/bluedroid/encoder/srce/sbc_enc_bit_alloc_mono.c"
        "${_BTSTACK_DIR}/3rd-party/bluedroid/encoder/srce/sbc_enc_bit_alloc_ste.c"
        "${_BTSTACK_DIR}/3rd-party/bluedroid/encoder/srce/sbc_enc_coeffs.c"
        "${_BTSTACK_DIR}/3rd-party/bluedroid/encoder/srce/sbc_encoder.c"
        "${_BTSTACK_DIR}/3rd-party/bluedroid/encoder/srce/sbc_packing.c"
        "${_BTSTACK_DIR}/3rd-party/rijndael/rijndael.c"
        "${_BTSTACK_DIR}/platform/windows/btstack_run_loop_windows.c"
        "${_BTSTACK_DIR}/platform/windows/btstack_tlv_windows.c"
        "${_BTSTACK_DIR}/platform/windows/hci_dump_windows_fs.c"
        "${_BTSTACK_DIR}/platform/windows/hci_dump_windows_stdout.c"
        "${_BTSTACK_DIR}/platform/windows/hci_transport_h2_winusb.c"
    )
    set_target_properties(btstack_classic_winusb PROPERTIES
        C_STANDARD 99
        C_STANDARD_REQUIRED ON
    )
    target_include_directories(btstack_classic_winusb
        PUBLIC
            "${CMAKE_CURRENT_SOURCE_DIR}/btstack_config"
            "${_BTSTACK_DIR}/src"
            "${_BTSTACK_DIR}/platform/windows"
        PRIVATE
            "${_BTSTACK_DIR}/src/classic"
            "${_BTSTACK_DIR}/3rd-party/bluedroid/encoder/include"
            "${_BTSTACK_DIR}/3rd-party/rijndael"
            "${_BTSTACK_DIR}/platform/posix"
    )
    target_link_libraries(btstack_classic_winusb PUBLIC setupapi winusb)
    if(MSVC)
        target_compile_options(btstack_classic_winusb PRIVATE /W0)
        target_compile_definitions(btstack_classic_winusb PRIVATE _CRT_SECURE_NO_WARNINGS)
    else()
        target_compile_options(btstack_classic_winusb PRIVATE -w)
    endif()
endif()

add_library(sony-ldac-engine STATIC
    src/AacA2dpSpec.cpp
    src/AvrcpMediaBridge.cpp
    src/LdacA2dpSpec.cpp
    src/AudioResampler.cpp
    src/LdacEncoder.cpp
)
target_compile_features(sony-ldac-engine PUBLIC cxx_std_20)
target_include_directories(sony-ldac-engine
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
target_link_libraries(sony-ldac-engine PUBLIC ldacBT_static)

if(WIN32)
    target_link_libraries(sony-ldac-engine
        PUBLIC
            windowsapp
            ole32
            uuid
            user32
    )
endif()

if(TARGET btstack_classic_winusb)
    target_sources(sony-ldac-engine PRIVATE
        src/AacEncoder.cpp
        src/PersistentBtstackTlv.cpp
        src/WinUsbAdapterProbe.cpp
        src/WinUsbDriverInstaller.cpp
        src/WasapiLoopbackCapture.cpp
        src/NativeLdacEngine.cpp
    )
    target_link_libraries(sony-ldac-engine
        PUBLIC
            btstack_classic_winusb
            sony-transport
            setupapi
            winusb
            newdev
            cfgmgr32
            shell32
            user32
            ole32
            uuid
            avrt
            winmm
            mfplat
            mfuuid
    )
    target_compile_definitions(sony-ldac-engine PUBLIC SONY_HAS_NATIVE_LDAC_ENGINE=1)
endif()

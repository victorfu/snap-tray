# QHotkey treats a press as auto-repeat when the previous key release has the
# same X11 timestamp, without checking that it was the same key. A hotkey sent
# in the same millisecond as another key's release (Esc, then the capture
# hotkey) is lost (#531). Build a corrected copy; the fetched source stays clean.
function(snaptray_patch_qhotkey_x11 qhotkey_source_dir)
    set(original "${qhotkey_source_dir}/QHotkey/qhotkey_x11.cpp")
    set(patched "${CMAKE_BINARY_DIR}/generated/qhotkey_x11.cpp")
    set(broken "if(this->prevHandledEvent.time == keyEvent.time) return false;")
    set(fixed "if(this->prevHandledEvent.time == keyEvent.time && this->prevHandledEvent.detail == keyEvent.detail) return false;")

    file(READ "${original}" contents)
    string(FIND "${contents}" "${broken}" position)
    if(position EQUAL -1)
        message(WARNING "QHotkey's X11 auto-repeat check changed; review cmake/PatchQHotkeyX11.cmake")
        return()
    endif()
    string(REPLACE "${broken}" "${fixed}" contents "${contents}")
    file(CONFIGURE OUTPUT "${patched}" CONTENT "${contents}" @ONLY)

    get_target_property(sources qhotkey SOURCES)
    list(FILTER sources EXCLUDE REGEX "qhotkey_x11\\.cpp$")
    set_target_properties(qhotkey PROPERTIES SOURCES "${sources}")
    target_sources(qhotkey PRIVATE "${patched}")
endfunction()

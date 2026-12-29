// Window helper for mac_matrix.py. Needs Accessibility permission for the
// terminal that runs it.
//   mac_window place <pid> <x> <y> <width> <height>   first titled standard window, in points
//   mac_window front <pid>
//   mac_window warp <x> <y>
//   mac_window scale                                  backing scale of the main display
//   mac_window loaded <pid>                           succeeds once a web page has loaded
import AppKit

let arguments = CommandLine.arguments
func fail(_ message: String) -> Never {
    FileHandle.standardError.write((message + "\n").data(using: .utf8)!)
    exit(1)
}
if arguments.count == 2, arguments[1] == "scale" {
    guard let screen = NSScreen.main else { fail("no display") }
    print(Int(screen.backingScaleFactor))
    exit(0)
}
guard arguments.count >= 3 else { fail("usage: mac_window place|front|warp|scale|loaded ...") }

switch arguments[1] {
case "place":
    guard arguments.count == 7, let pid = pid_t(arguments[2]) else { fail("place <pid> <x> <y> <width> <height>") }
    let numbers = arguments[3...].compactMap { Double($0) }
    guard numbers.count == 4 else { fail("place takes four numbers") }
    // A browser can own helper windows, and a status bubble has a title too.
    // Take the first standard window that reports a title.
    var value: CFTypeRef?
    AXUIElementCopyAttributeValue(AXUIElementCreateApplication(pid), "AXWindows" as CFString, &value)
    let titled = (value as? [AXUIElement])?.first { candidate in
        var title: CFTypeRef?
        var subrole: CFTypeRef?
        AXUIElementCopyAttributeValue(candidate, "AXSubrole" as CFString, &subrole)
        return subrole as? String == "AXStandardWindow"
            && AXUIElementCopyAttributeValue(candidate, "AXTitle" as CFString, &title) == .success && title is String
    }
    guard let window = titled else { fail("no readable window") }
    var origin = CGPoint(x: numbers[0], y: numbers[1])
    var size = CGSize(width: numbers[2], height: numbers[3])
    // Moving first lets a window that was partly off screen take the size.
    for _ in 0..<2 {
        AXUIElementSetAttributeValue(window, "AXPosition" as CFString, AXValueCreate(.cgPoint, &origin)!)
        AXUIElementSetAttributeValue(window, "AXSize" as CFString, AXValueCreate(.cgSize, &size)!)
    }
    AXUIElementPerformAction(window, "AXRaise" as CFString)
    var placed: CFTypeRef?
    var actual = CGSize.zero
    AXUIElementCopyAttributeValue(window, "AXSize" as CFString, &placed)
    guard let read = placed, AXValueGetValue(read as! AXValue, .cgSize, &actual) else { fail("window size unreadable") }
    guard actual == size else { fail("window is \(Int(actual.width)) x \(Int(actual.height)), not the requested size") }
case "front":
    guard let pid = pid_t(arguments[2]), let app = NSRunningApplication(processIdentifier: pid) else {
        fail("no such application")
    }
    guard app.activate(options: [.activateAllWindows]) else { fail("activation refused") }
case "warp":
    guard arguments.count == 4, let x = Double(arguments[2]), let y = Double(arguments[3]) else { fail("warp <x> <y>") }
    let point = CGPoint(x: x, y: y)
    CGWarpMouseCursorPosition(point)
    CGEvent(mouseEventSource: nil, mouseType: .mouseMoved, mouseCursorPosition: point, mouseButton: .left)?
        .post(tap: .cghidEventTap)
case "loaded":
    // Succeeds once a web page in the application reports that it has loaded.
    guard arguments.count == 3, let pid = pid_t(arguments[2]) else { fail("loaded <pid>") }
    var queue = [AXUIElementCreateApplication(pid)]
    var visited = 0
    var found = false
    while !queue.isEmpty && visited < 2000 {
        let element = queue.removeFirst()
        visited += 1
        var role: CFTypeRef?
        AXUIElementCopyAttributeValue(element, "AXRole" as CFString, &role)
        if role as? String == "AXWebArea" {
            var loaded: CFTypeRef?
            AXUIElementCopyAttributeValue(element, "AXLoaded" as CFString, &loaded)
            guard loaded as? Bool == true else { fail("page still loading") }
            found = true
            continue  // The page's own tree is large and holds no other page of interest.
        }
        var children: CFTypeRef?
        AXUIElementCopyAttributeValue(element, "AXChildren" as CFString, &children)
        queue.append(contentsOf: children as? [AXUIElement] ?? [])
    }
    guard found else { fail("no web page found") }
default:
    fail("unknown command")
}

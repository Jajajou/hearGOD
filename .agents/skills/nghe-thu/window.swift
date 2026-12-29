// Prints the id of the biggest hearGOD window, for screencapture -l.
import CoreGraphics
let all = CGWindowListCopyWindowInfo([.optionAll], kCGNullWindowID) as? [[String: Any]] ?? []
let mine = all.filter { $0["kCGWindowOwnerName"] as? String == "hearGOD" }
func height(_ w: [String: Any]) -> Double { (w["kCGWindowBounds"] as? [String: Double])?["Height"] ?? 0 }
if let w = mine.max(by: { height($0) < height($1) }), let id = w["kCGWindowNumber"] { print(id) }

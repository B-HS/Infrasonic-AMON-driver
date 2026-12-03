import SwiftUI

@main
struct AmonPanelApp: App {
    var body: some Scene {
        WindowGroup {
            ContentView()
                .frame(minWidth: 480, minHeight: 430)
        }
        .windowResizability(.contentSize)
        .defaultSize(width: 480, height: 430)
    }
}

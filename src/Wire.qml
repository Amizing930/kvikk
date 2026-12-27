import QtQuick
import QtQuick.Shapes

// A wire between two blocks. Loops go above the blocks.
Item {
    id: root
    property real fromX: 0
    property real fromY: 0
    property real toX: 0
    property real toY: 0
    readonly property bool back: toX < fromX
    readonly property real reach: back ? 90 : Math.max(30, (toX - fromX) / 2)
    readonly property real rise: back ? -110 : 0

    Shape {
        // Smoother lines, from Qt 6.6.
        Component.onCompleted: if ("preferredRendererType" in this) this["preferredRendererType"] = Shape.CurveRenderer
        ShapePath {
            strokeColor: win.c.line
            strokeWidth: 2
            fillColor: "transparent"
            capStyle: ShapePath.RoundCap
            startX: root.fromX
            startY: root.fromY
            PathCubic {
                x: root.toX
                y: root.toY
                control1X: root.fromX + root.reach
                control1Y: root.fromY + root.rise
                control2X: root.toX - root.reach
                control2Y: root.toY + root.rise
            }
        }
    }
}

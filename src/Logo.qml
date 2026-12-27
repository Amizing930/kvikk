import QtQuick
import QtQuick.Shapes

// share/kvikk-small.svg in the current theme's colors.
Item {
    id: root
    readonly property real unit: width / 12
    component Part: Rectangle { color: win.c.fg }

    Part { width: 3 * root.unit; height: 12 * root.unit }
    Part { x: 8 * root.unit; width: 4 * root.unit; height: 4 * root.unit }
    Part { x: 8 * root.unit; y: 8 * root.unit; width: 4 * root.unit; height: 4 * root.unit }
    Shape {
        // Smoother lines, from Qt 6.6.
        Component.onCompleted: if ("preferredRendererType" in this) this["preferredRendererType"] = Shape.CurveRenderer
        ShapePath {
            strokeColor: win.c.fg
            strokeWidth: 1.5 * root.unit
            fillColor: "transparent"
            // A square cap would stick out below the block.
            capStyle: ShapePath.FlatCap
            startX: 10 * root.unit
            startY: root.unit
            PathLine { x: 3 * root.unit; y: 6 * root.unit }
            PathLine { x: 10 * root.unit; y: 11 * root.unit }
        }
    }
}

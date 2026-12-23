// The one battery drawing used by GPU Orbit (menu Power icon, the widget's limit and Not charging marks):
// a horizontal outline with a terminal nub, and
//   mode "normal"   - the charge level inside
//   mode "charging" - the level plus a bolt in the middle (with a gap round it so it reads over the level)
//   mode "off"      - empty, struck through (Not charging), with a gap either side of the strike
// Drawn in a 20 x 12 unit box, scaled to `width`. `strokePx` is the outline's thickness at the final
// size (the menu uses 1.5 px, about the weight of Material Symbols' heart at 18 px).

import QtQuick
import QtQuick.Shapes

Item {
    id: g
    property string mode: "normal"
    property real level: 100              // 0..100
    property color color: "white"
    property color gapColor: "transparent" // what's behind it (cut round the bolt / strike)
    property real strokePx: 1.5
    readonly property real u: width / 20
    readonly property real sw: strokePx / u  // stroke in box units
    height: width * 12 / 20

    Item {
        width: 20; height: 12
        transform: Scale { xScale: g.u; yScale: g.u }

        // body and nub
        Rectangle {
            x: g.sw / 2; y: g.sw / 2
            width: 17.4 - g.sw; height: 12 - g.sw
            radius: 2.8 - g.sw / 2
            color: "transparent"; border.color: g.color; border.width: g.sw
            antialiasing: true
        }
        Rectangle { x: 17.9; y: 4; width: 1.7; height: 4; radius: 0.8; color: g.color; antialiasing: true }
        // charge level
        Rectangle {
            visible: g.mode !== "off" && g.level > 0
            x: g.sw + 1.1; y: g.sw + 1.1
            height: 12 - 2 * (g.sw + 1.1)
            width: Math.max(height * 0.4, (17.4 - 2 * (g.sw + 1.1)) * Math.min(100, g.level) / 100)
            radius: Math.max(0.6, 1.7 - g.sw)
            color: g.color
            antialiasing: true
        }
        Shape {
            width: 20; height: 12
            antialiasing: true
            preferredRendererType: Shape.CurveRenderer
            // bolt: a gap in the background colour, then the bolt in the gap colour's opposite: the
            // outline colour where it sits on the empty part, cut out of the level where it overlaps it
            ShapePath {
                strokeColor: g.mode === "charging" ? g.gapColor : "transparent"
                strokeWidth: 1.6; joinStyle: ShapePath.RoundJoin
                fillColor: g.mode === "charging" ? g.gapColor : "transparent"
                startX: 10.0; startY: 1.8
                PathLine { x: 6.4; y: 6.6 }
                PathLine { x: 8.7; y: 6.6 }
                PathLine { x: 7.6; y: 10.2 }
                PathLine { x: 11.2; y: 5.4 }
                PathLine { x: 8.9; y: 5.4 }
                PathLine { x: 10.0; y: 1.8 }
            }
            ShapePath {
                strokeColor: "transparent"
                fillColor: g.mode === "charging" ? g.color : "transparent"
                joinStyle: ShapePath.RoundJoin
                startX: 10.0; startY: 1.8
                PathLine { x: 6.4; y: 6.6 }
                PathLine { x: 8.7; y: 6.6 }
                PathLine { x: 7.6; y: 10.2 }
                PathLine { x: 11.2; y: 5.4 }
                PathLine { x: 8.9; y: 5.4 }
                PathLine { x: 10.0; y: 1.8 }
            }
            // strike (Not charging): a gap, then the line
            ShapePath {
                strokeColor: g.mode === "off" ? g.gapColor : "transparent"
                strokeWidth: g.sw * 2.4; capStyle: ShapePath.RoundCap; fillColor: "transparent"
                startX: 1.2; startY: 12.6
                PathLine { x: 18.0; y: -0.6 }
            }
            ShapePath {
                strokeColor: g.mode === "off" ? g.color : "transparent"
                strokeWidth: g.sw; capStyle: ShapePath.RoundCap; fillColor: "transparent"
                startX: 1.2; startY: 12.6
                PathLine { x: 18.0; y: -0.6 }
            }
        }
    }
}

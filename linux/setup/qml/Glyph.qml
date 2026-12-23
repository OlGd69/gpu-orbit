import QtQuick
import QtQuick.Shapes

// The two systems' glyphs in one colour, as in setup/Dual.cs: Tux (100 x 120; eyes, beak and belly are holes) and Windows.
Item {
    id: g
    property string kind: "tux"
    property color color: "#e6e1e5"
    readonly property real k: kind === "tux" ? height / 120 : height / 100
    width: (kind === "tux" ? 100 : 100) * k
    Shape {
        scale: g.k
        transformOrigin: Item.TopLeft
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            fillColor: g.color; strokeColor: "transparent"; fillRule: ShapePath.OddEvenFill
            PathSvg {
                path: g.kind === "tux"
                    ? "M50,2 C35,2 29,13 29,27 C29,39 25,45 19,56 C12,69 10,80 13,91 C15,99 22,104 31,104 L69,104 C78,104 85,99 87,91 C90,80 88,69 81,56 C75,45 71,39 71,27 C71,13 65,2 50,2 Z M42,17 A4.2,5.2 0 1 1 41.99,17 Z M58,17 A4.2,5.2 0 1 1 57.99,17 Z M50,30 L58,34.5 C55,40 45,40 42,34.5 Z M50,48 C39,48 31,64 31,77 C31,88 39,94 50,94 C61,94 69,88 69,77 C69,64 61,48 50,48 Z"
                    : "M0,0 H47 V47 H0 Z M53,0 H100 V47 H53 Z M0,53 H47 V100 H0 Z M53,53 H100 V100 H53 Z"
            }
        }
        ShapePath {
            fillColor: g.kind === "tux" ? g.color : "transparent"; strokeColor: "transparent"
            PathSvg { path: g.kind === "tux" ? "M18,109 H43 A5,5 0 0 1 43,119 H18 A5,5 0 0 1 18,109 Z M57,109 H82 A5,5 0 0 1 82,119 H57 A5,5 0 0 1 57,109 Z" : "" }
        }
    }
}

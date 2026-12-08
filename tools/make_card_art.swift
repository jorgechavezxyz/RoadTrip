// Draws the card table art: a standard deck with full court figures, the
// colour-matching deck, card backs, a soft shadow and the wood grain.
// Every image is original and drawn here with CoreGraphics.
//
//   swiftc -O tools/make_card_art.swift -o /tmp/make_card_art
//   /tmp/make_card_art src/card_art [preview-dir]
//
// Writes 8-bit palettised atlases (.idx, linear rows, plus a 256-entry
// RGBA .pal), and wood textures as RGB565 (.565).
import Foundation
import CoreGraphics
import CoreText
import ImageIO
import UniformTypeIdentifiers

let outDir = CommandLine.arguments.count > 1 ? CommandLine.arguments[1] : "src/card_art"
let previewDir = CommandLine.arguments.count > 2 ? CommandLine.arguments[2] : nil
let SS: CGFloat = 8 // supersampling: draw at 8x, then average down

// MARK: - Small helpers

func rgb(_ r: Int, _ g: Int, _ b: Int, _ a: CGFloat = 1) -> CGColor {
    CGColor(srgbRed: CGFloat(r) / 255, green: CGFloat(g) / 255, blue: CGFloat(b) / 255, alpha: a)
}

final class Canvas {
    let w: Int, h: Int
    let ctx: CGContext
    init(units w: Int, _ h: Int) {
        self.w = w; self.h = h
        ctx = CGContext(data: nil, width: Int(CGFloat(w) * SS), height: Int(CGFloat(h) * SS),
                        bitsPerComponent: 8, bytesPerRow: 0, space: CGColorSpace(name: CGColorSpace.sRGB)!,
                        bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
        // y runs down, in card units
        ctx.translateBy(x: 0, y: CGFloat(h) * SS)
        ctx.scaleBy(x: SS, y: -SS)
        ctx.setLineJoin(.round)
        ctx.setLineCap(.round)
    }
    /// Average SS x SS blocks into straight (non-premultiplied) RGBA.
    func pixels() -> [UInt8] {
        let data = ctx.data!.assumingMemoryBound(to: UInt8.self)
        let bw = ctx.bytesPerRow, s = Int(SS)
        var out = [UInt8](repeating: 0, count: w * h * 4)
        for y in 0..<h {
            for x in 0..<w {
                var acc = [Int](repeating: 0, count: 4)
                for dy in 0..<s {
                    let row = data + (y * s + dy) * bw + x * s * 4
                    for dx in 0..<s { for c in 0..<4 { acc[c] += Int(row[dx * 4 + c]) } }
                }
                let n = s * s
                let a = acc[3] / n
                let o = (y * w + x) * 4
                out[o + 3] = UInt8(a)
                for c in 0..<3 {
                    out[o + c] = a > 0 ? UInt8(min(255, acc[c] * 255 / max(1, acc[3]))) : 0
                }
            }
        }
        return out
    }
}

extension CGContext {
    func fill(_ path: CGPath, _ color: CGColor) { addPath(path); setFillColor(color); fillPath() }
    func stroke(_ path: CGPath, _ color: CGColor, _ width: CGFloat) {
        addPath(path); setStrokeColor(color); setLineWidth(width); strokePath()
    }
    func fillStroke(_ path: CGPath, _ fillColor: CGColor, _ line: CGColor, _ width: CGFloat) {
        fill(path, fillColor); stroke(path, line, width)
    }
    func with(_ body: () -> Void) { saveGState(); body(); restoreGState() }
}

func ellipse(_ cx: CGFloat, _ cy: CGFloat, _ rx: CGFloat, _ ry: CGFloat) -> CGPath {
    CGPath(ellipseIn: CGRect(x: cx - rx, y: cy - ry, width: rx * 2, height: ry * 2), transform: nil)
}
func rrect(_ x: CGFloat, _ y: CGFloat, _ w: CGFloat, _ h: CGFloat, _ r: CGFloat) -> CGPath {
    CGPath(roundedRect: CGRect(x: x, y: y, width: w, height: h), cornerWidth: r, cornerHeight: r, transform: nil)
}
func poly(_ pts: [(CGFloat, CGFloat)], closed: Bool = true) -> CGPath {
    let p = CGMutablePath()
    p.move(to: CGPoint(x: pts[0].0, y: pts[0].1))
    for q in pts.dropFirst() { p.addLine(to: CGPoint(x: q.0, y: q.1)) }
    if closed { p.closeSubpath() }
    return p
}
func pt(_ x: CGFloat, _ y: CGFloat) -> CGPoint { CGPoint(x: x, y: y) }

/// Draw text centred on (cx, cy) by its glyph bounds, in a y-down context.
func drawText(_ ctx: CGContext, _ text: String, font name: String, size: CGFloat, cx: CGFloat, cy: CGFloat,
              color: CGColor, squeeze: CGFloat = 1, outline: CGColor? = nil, outlineWidth: CGFloat = 0,
              italic: CGFloat = 0) {
    let font = CTFontCreateWithName(name as CFString, size, nil)
    let attr = NSAttributedString(string: text, attributes: [
        NSAttributedString.Key(kCTFontAttributeName as String): font,
        NSAttributedString.Key(kCTForegroundColorAttributeName as String): color])
    let line = CTLineCreateWithAttributedString(attr)
    let b = CTLineGetBoundsWithOptions(line, .useGlyphPathBounds)
    ctx.with {
        ctx.translateBy(x: cx, y: cy)
        ctx.concatenate(CGAffineTransform(a: squeeze, b: 0, c: -italic, d: 1, tx: 0, ty: 0))
        ctx.scaleBy(x: 1, y: -1)
        ctx.textPosition = CGPoint(x: -b.midX, y: -b.midY)
        if let outline = outline {
            ctx.setTextDrawingMode(.stroke)
            ctx.setStrokeColor(outline)
            ctx.setLineWidth(outlineWidth)
            CTLineDraw(line, ctx)
            ctx.textPosition = CGPoint(x: -b.midX, y: -b.midY)
            ctx.setTextDrawingMode(.fill)
        }
        CTLineDraw(line, ctx)
    }
}

// MARK: - Suits

enum Suit: Int { case spades, hearts, diamonds, clubs }
let cardRed = rgb(198, 28, 42), cardBlack = rgb(24, 24, 30)
func suitColor(_ s: Suit) -> CGColor { s == .hearts || s == .diamonds ? cardRed : cardBlack }

/// Suit shape of the given height, centred on the origin, point down for hearts.
func suitPath(_ s: Suit) -> CGPath {
    let p = CGMutablePath()
    switch s {
    case .hearts:
        p.move(to: pt(0, 0.48))
        p.addCurve(to: pt(-0.5, -0.12), control1: pt(-0.16, 0.30), control2: pt(-0.5, 0.14))
        p.addCurve(to: pt(0, -0.27), control1: pt(-0.5, -0.44), control2: pt(-0.1, -0.5))
        p.addCurve(to: pt(0.5, -0.12), control1: pt(0.1, -0.5), control2: pt(0.5, -0.44))
        p.addCurve(to: pt(0, 0.48), control1: pt(0.5, 0.14), control2: pt(0.16, 0.30))
    case .diamonds:
        p.move(to: pt(0, -0.5))
        p.addQuadCurve(to: pt(0.38, 0), control: pt(0.15, -0.2))
        p.addQuadCurve(to: pt(0, 0.5), control: pt(0.15, 0.2))
        p.addQuadCurve(to: pt(-0.38, 0), control: pt(-0.15, 0.2))
        p.addQuadCurve(to: pt(0, -0.5), control: pt(-0.15, -0.2))
    case .spades:
        p.move(to: pt(0, -0.5))
        p.addCurve(to: pt(0.5, 0.1), control1: pt(0.14, -0.28), control2: pt(0.5, -0.1))
        p.addCurve(to: pt(0.04, 0.2), control1: pt(0.5, 0.36), control2: pt(0.14, 0.38))
        p.addQuadCurve(to: pt(0.2, 0.5), control: pt(0.06, 0.42))
        p.addLine(to: pt(-0.2, 0.5))
        p.addQuadCurve(to: pt(-0.04, 0.2), control: pt(-0.06, 0.42))
        p.addCurve(to: pt(-0.5, 0.1), control1: pt(-0.14, 0.38), control2: pt(-0.5, 0.36))
        p.addCurve(to: pt(0, -0.5), control1: pt(-0.5, -0.1), control2: pt(-0.14, -0.28))
    case .clubs:
        let r: CGFloat = 0.215
        p.addEllipse(in: CGRect(x: -r, y: -0.5, width: 2 * r, height: 2 * r))
        p.addEllipse(in: CGRect(x: -0.5, y: -0.12, width: 2 * r, height: 2 * r))
        p.addEllipse(in: CGRect(x: 0.5 - 2 * r, y: -0.12, width: 2 * r, height: 2 * r))
        p.addPath(poly([(-0.1, -0.1), (0.1, -0.1), (0.12, 0.1), (-0.12, 0.1)]))
        p.move(to: pt(0.035, 0.05))
        p.addQuadCurve(to: pt(0.2, 0.5), control: pt(0.05, 0.42))
        p.addLine(to: pt(-0.2, 0.5))
        p.addQuadCurve(to: pt(-0.035, 0.05), control: pt(-0.05, 0.42))
        p.closeSubpath()
    }
    return p
}

func drawPip(_ ctx: CGContext, _ s: Suit, _ x: CGFloat, _ y: CGFloat, _ size: CGFloat,
             flip: Bool = false, color: CGColor? = nil) {
    ctx.with {
        ctx.translateBy(x: x, y: y)
        if flip { ctx.rotate(by: .pi) }
        ctx.scaleBy(x: size, y: size)
        ctx.fill(suitPath(s), color ?? suitColor(s))
    }
}

// MARK: - Standard deck

let CW = 56, CH = 80           // card tile in texels (and drawing units)
let paper = rgb(251, 248, 240)
let cardEdge = rgb(150, 145, 135)
let gold = rgb(232, 182, 52), goldDark = rgb(150, 100, 22)
let skin = rgb(246, 214, 178), skinShade = rgb(214, 168, 128)
let lineInk = rgb(38, 30, 30)
let ermine = rgb(252, 252, 248)

func cardBody(_ ctx: CGContext, fill: CGColor = paper) {
    let outline = rrect(0.6, 0.6, CGFloat(CW) - 1.2, CGFloat(CH) - 1.2, 4.6)
    ctx.fillStroke(outline, fill, cardEdge, 0.9)
}

let rankNames = ["A", "2", "3", "4", "5", "6", "7", "8", "9", "10", "J", "Q", "K"]

func cornerIndex(_ ctx: CGContext, rank: Int, suit: Suit) {
    for flip in [false, true] {
        ctx.with {
            if flip { ctx.translateBy(x: CGFloat(CW), y: CGFloat(CH)); ctx.rotate(by: .pi) }
            let name = rankNames[rank - 1]
            // large, condensed and bold so it reads on a small PSP screen
            drawText(ctx, name, font: "AvenirNextCondensed-Heavy", size: name == "10" ? 17 : 18.5, cx: 7.4,
                     cy: 10.4, color: suitColor(suit), squeeze: name == "10" ? 0.7 : 1)
            drawPip(ctx, suit, 7.4, 23.4, 9.4)
        }
    }
}

// pip columns and rows for the number cards
let colL: CGFloat = 18.5, colC: CGFloat = 28, colR: CGFloat = 37.5
let rowT: CGFloat = 13.5, rowB: CGFloat = 66.5
func pipLayout(_ rank: Int) -> [(CGFloat, CGFloat)] {
    let m = (rowT + rowB) / 2, q1 = rowT + (rowB - rowT) / 3, q2 = rowT + 2 * (rowB - rowT) / 3
    switch rank {
    case 2: return [(colC, rowT), (colC, rowB)]
    case 3: return [(colC, rowT), (colC, m), (colC, rowB)]
    case 4: return [(colL, rowT), (colR, rowT), (colL, rowB), (colR, rowB)]
    case 5: return pipLayout(4) + [(colC, m)]
    case 6: return pipLayout(4) + [(colL, m), (colR, m)]
    case 7: return pipLayout(6) + [(colC, (rowT + m) / 2)]
    case 8: return pipLayout(6) + [(colC, (rowT + m) / 2), (colC, (m + rowB) / 2)]
    case 9: return [(colL, rowT), (colR, rowT), (colL, q1), (colR, q1), (colL, q2), (colR, q2),
                    (colL, rowB), (colR, rowB), (colC, m)]
    case 10: return [(colL, rowT), (colR, rowT), (colL, q1), (colR, q1), (colL, q2), (colR, q2),
                     (colL, rowB), (colR, rowB), (colC, (rowT + q1) / 2), (colC, (q2 + rowB) / 2)]
    default: return []
    }
}

func drawNumberCard(_ ctx: CGContext, rank: Int, suit: Suit) {
    cardBody(ctx)
    if rank == 1 {
        if suit == .spades {
            // an ornate ace: a large spade inside a gold wreath
            let ring = ellipse(28, 40, 15, 15)
            ctx.stroke(ring, gold, 1.3)
            for i in 0..<16 {
                let a = CGFloat(i) * .pi / 8
                ctx.fill(ellipse(28 + cos(a) * 15, 40 + sin(a) * 15, 1.6, 0.9), goldDark)
            }
            drawPip(ctx, .spades, 28, 39.5, 23)
            drawPip(ctx, .spades, 28, 38.5, 9, color: rgb(196, 160, 70))
        } else {
            drawPip(ctx, suit, 28, 40, 22)
        }
    } else {
        let size: CGFloat = rank >= 9 ? 9.6 : 10.6
        for (x, y) in pipLayout(rank) { drawPip(ctx, suit, x, y, size, flip: y > 40.5) }
    }
    cornerIndex(ctx, rank: rank, suit: suit)
}

// MARK: - Court figures

struct Palette {
    let robe: CGColor, robeDark: CGColor, panel: CGColor, trim: CGColor, hair: CGColor
}
func palette(_ s: Suit) -> Palette {
    switch s {
    case .spades: return Palette(robe: rgb(36, 68, 158), robeDark: rgb(22, 40, 100), panel: rgb(200, 40, 46),
                                 trim: gold, hair: rgb(150, 150, 160))
    case .hearts: return Palette(robe: rgb(200, 40, 46), robeDark: rgb(130, 22, 30), panel: rgb(36, 68, 158),
                                 trim: gold, hair: rgb(120, 70, 30))
    case .diamonds: return Palette(robe: rgb(232, 176, 44), robeDark: rgb(170, 118, 20), panel: rgb(200, 40, 46),
                                   trim: rgb(36, 68, 158), hair: rgb(70, 45, 25))
    case .clubs: return Palette(robe: rgb(42, 120, 74), robeDark: rgb(24, 76, 44), panel: rgb(232, 176, 44),
                                trim: rgb(200, 40, 46), hair: rgb(170, 90, 40))
    }
}

enum Court { case jack, queen, king }

// Half figure in a 34 x 35 box; y = 35 is the centre of the card, where the
// mirrored half takes over.
func drawHalfFigure(_ ctx: CGContext, _ court: Court, _ suit: Suit) {
    let p = palette(suit)
    let ink: CGFloat = 0.5
    let steel = rgb(218, 224, 234), wood = rgb(136, 84, 42)
    let hx: CGFloat = 16, hy: CGFloat = 12.6   // centre of the face
    let fx: CGFloat = 4.9, fy: CGFloat = 5.8   // face radii

    // what the figure holds, behind everything else
    func handRight() { ctx.fillStroke(ellipse(27.2, 27.6, 1.9, 1.7), skin, lineInk, 0.4) }
    switch court {
    case .king:
        switch suit {
        case .spades, .hearts:
            ctx.fillStroke(poly([(26.3, 3.5), (28.1, 3.5), (28.1, 25), (26.3, 25)]), steel, lineInk, ink)
            ctx.fillStroke(poly([(27.2, 1), (28.1, 3.6), (26.3, 3.6)]), steel, lineInk, 0.3)
            ctx.stroke(poly([(27.2, 4), (27.2, 24)], closed: false), rgb(170, 176, 190), 0.4)
            ctx.fillStroke(rrect(23.4, 24.6, 7.6, 1.8, 0.7), gold, goldDark, ink)
        case .diamonds:
            ctx.fillStroke(rrect(26.5, 3, 1.5, 30, 0.6), wood, lineInk, ink)
            let head = CGMutablePath()
            head.move(to: pt(28, 3.4)); head.addQuadCurve(to: pt(28, 12.4), control: pt(34.5, 7.9)); head.closeSubpath()
            ctx.fillStroke(head, steel, lineInk, ink)
        case .clubs:
            ctx.fillStroke(rrect(26.6, 6, 1.4, 26, 0.6), gold, goldDark, ink)
            ctx.fillStroke(ellipse(27.3, 4.6, 2.5, 2.5), p.panel, goldDark, ink)
            ctx.fill(poly([(26.9, 0.6), (27.7, 0.6), (27.7, 2.4), (26.9, 2.4)]), gold)
            ctx.fill(poly([(26.2, 1.2), (28.4, 1.2), (28.4, 1.8), (26.2, 1.8)]), gold)
        }
    case .queen:
        let veil = CGMutablePath()
        veil.move(to: pt(hx - 6.5, 6)); veil.addQuadCurve(to: pt(hx + 6.5, 6), control: pt(hx, -1.5))
        veil.addQuadCurve(to: pt(hx + 10.5, 24), control: pt(hx + 11, 12))
        veil.addLine(to: pt(hx - 10.5, 24)); veil.addQuadCurve(to: pt(hx - 6.5, 6), control: pt(hx - 11, 12))
        ctx.fillStroke(veil, p.panel, lineInk, ink)
    case .jack:
        ctx.fillStroke(rrect(4.6, 2, 1.5, 31, 0.6), wood, lineInk, ink)
        ctx.fillStroke(poly([(5.35, 0), (6.4, 2.4), (4.3, 2.4)]), steel, lineInk, 0.3)
        let blade = CGMutablePath()
        blade.move(to: pt(4.6, 3.6)); blade.addQuadCurve(to: pt(4.6, 10.5), control: pt(-1.2, 7)); blade.closeSubpath()
        ctx.fillStroke(blade, steel, lineInk, ink)
        ctx.fillStroke(poly([(6.1, 5), (8.8, 6.8), (6.1, 8.2)]), steel, lineInk, ink)
    }

    // hair behind the face
    switch court {
    case .king: ctx.fillStroke(ellipse(hx, hy + 0.5, fx + 1.8, fy + 1.2), p.hair, lineInk, ink)
    case .queen:
        let hair = CGMutablePath()
        hair.move(to: pt(hx - 5.5, 8)); hair.addQuadCurve(to: pt(hx + 5.5, 8), control: pt(hx, 2.5))
        hair.addQuadCurve(to: pt(hx + 7.4, 23), control: pt(hx + 9, 16))
        hair.addLine(to: pt(hx - 7.4, 23)); hair.addQuadCurve(to: pt(hx - 5.5, 8), control: pt(hx - 9, 16))
        ctx.fillStroke(hair, rgb(224, 176, 66), lineInk, ink)
    case .jack: ctx.fillStroke(ellipse(hx, hy + 0.6, fx + 1.4, fy + 0.6), p.hair, lineInk, ink)
    }

    // robe: square shoulders so the two halves read as one body
    let robe = CGMutablePath()
    robe.move(to: pt(hx - 3.5, 19.5))
    robe.addLine(to: pt(3, 22.5)); robe.addQuadCurve(to: pt(0.4, 26), control: pt(0.8, 23))
    robe.addLine(to: pt(0.4, 35)); robe.addLine(to: pt(33.6, 35)); robe.addLine(to: pt(33.6, 26))
    robe.addQuadCurve(to: pt(31, 22.5), control: pt(33.2, 23))
    robe.addLine(to: pt(hx + 3.5, 19.5)); robe.closeSubpath()
    ctx.fillStroke(robe, p.robe, lineInk, ink)
    // sleeve folds and a hem of suit marks
    ctx.stroke(poly([(4.5, 25), (4, 35)], closed: false), p.robeDark, 0.8)
    ctx.stroke(poly([(29.5, 25), (30, 35)], closed: false), p.robeDark, 0.8)
    for (x, y) in [(2.6, 30.0), (31.4, 30.0)] as [(CGFloat, CGFloat)] { drawPip(ctx, suit, x, y, 2.6, color: p.trim) }
    // front panel
    let panel = poly([(hx - 3, 20.5), (hx + 3, 20.5), (hx + 6.4, 35), (hx - 6.4, 35)])
    ctx.fillStroke(panel, p.panel, lineInk, ink)
    ctx.stroke(poly([(hx - 3, 20.5), (hx - 6.4, 35)], closed: false), p.trim, 1.0)
    ctx.stroke(poly([(hx + 3, 20.5), (hx + 6.4, 35)], closed: false), p.trim, 1.0)
    for (i, y) in [25.0, 28.6, 32.2].enumerated() {
        drawPip(ctx, suit, hx, CGFloat(y), i == 1 ? 3.2 : 2.4, color: p.trim)
    }
    // belt at the waist (the card's centre)
    ctx.fillStroke(poly([(0.4, 33.4), (33.6, 33.4), (33.6, 35), (0.4, 35)]), p.trim, lineInk, 0.35)

    // arms
    let rightArm = CGMutablePath()
    rightArm.move(to: pt(30.6, 23)); rightArm.addQuadCurve(to: pt(28.8, 29), control: pt(31.8, 27))
    rightArm.addLine(to: pt(25.6, 28.4)); rightArm.addQuadCurve(to: pt(26.6, 23.4), control: pt(25.8, 25))
    let leftArm = CGMutablePath()
    leftArm.move(to: pt(3.4, 23)); leftArm.addQuadCurve(to: pt(6, 30), control: pt(2.4, 28))
    leftArm.addLine(to: pt(10.4, 29.6)); leftArm.addQuadCurve(to: pt(7.2, 23.2), control: pt(7.4, 26))
    for arm in [rightArm, leftArm] {
        ctx.fillStroke(arm, p.robeDark, lineInk, ink)
    }
    // cuffs
    ctx.fillStroke(rrect(25.2, 26.6, 4.2, 1.5, 0.6), ermine, lineInk, 0.3)
    ctx.fillStroke(rrect(5.6, 28.2, 4.4, 1.5, 0.6), ermine, lineInk, 0.3)

    // collar
    switch court {
    case .king:
        let cape = CGMutablePath()
        cape.move(to: pt(hx - 8.5, 20.2)); cape.addQuadCurve(to: pt(hx + 8.5, 20.2), control: pt(hx, 26.8))
        cape.addLine(to: pt(hx + 8.5, 22.2)); cape.addQuadCurve(to: pt(hx - 8.5, 22.2), control: pt(hx, 28.4))
        cape.closeSubpath()
        ctx.fillStroke(cape, ermine, lineInk, ink)
        for x: CGFloat in [-6, -2, 2, 6] { ctx.fill(ellipse(hx + x, 22.6 + (abs(x) < 3 ? 2.3 : 0.9), 0.32, 0.55), lineInk) }
    case .queen:
        for i in 0..<9 {
            let t = CGFloat(i) / 8, x = hx - 5 + t * 10, y = 20.4 + 2.6 * sin(t * .pi)
            ctx.fillStroke(ellipse(x, y, 0.62, 0.62), rgb(252, 250, 240), lineInk, 0.2)
        }
        ctx.fillStroke(poly([(hx, 23.4), (hx + 1, 24.8), (hx, 26.2), (hx - 1, 24.8)]), p.robe == gold ? cardRed : p.robe, lineInk, 0.3)
    case .jack:
        let collar = CGMutablePath()
        collar.move(to: pt(hx - 5.4, 19.4)); collar.addQuadCurve(to: pt(hx + 5.4, 19.4), control: pt(hx, 24))
        collar.addLine(to: pt(hx + 4, 18.4)); collar.addQuadCurve(to: pt(hx - 4, 18.4), control: pt(hx, 21.4))
        collar.closeSubpath()
        ctx.fillStroke(collar, ermine, lineInk, ink)
    }

    // neck and face
    ctx.fillStroke(rrect(hx - 1.9, hy + 3.5, 3.8, 4.5, 1.2), skinShade, lineInk, ink)
    ctx.fillStroke(ellipse(hx, hy, fx, fy), skin, lineInk, ink)
    // ears
    if court != .queen {
        ctx.fillStroke(ellipse(hx - fx, hy + 0.4, 0.9, 1.4), skin, lineInk, 0.35)
        ctx.fillStroke(ellipse(hx + fx, hy + 0.4, 0.9, 1.4), skin, lineInk, 0.35)
    }
    // eyes, brows, nose, cheeks, mouth
    for dx: CGFloat in [-1.9, 1.9] {
        ctx.fillStroke(ellipse(hx + dx, hy - 0.8, 1.0, 0.6), rgb(255, 255, 255), lineInk, 0.25)
        ctx.fill(ellipse(hx + dx, hy - 0.75, 0.45, 0.48), rgb(46, 76, 128))
        ctx.stroke(poly([(hx + dx - 1.2, hy - 2.4), (hx + dx, hy - 2.75), (hx + dx + 1.2, hy - 2.4)], closed: false),
                   court == .queen ? rgb(150, 100, 40) : p.hair == ermine ? lineInk : lineInk, 0.45)
    }
    ctx.stroke(poly([(hx + 0.1, hy - 0.4), (hx - 0.6, hy + 1.8), (hx + 0.4, hy + 2.0)], closed: false), skinShade, 0.55)
    ctx.fill(ellipse(hx - 2.6, hy + 1.6, 1.1, 0.7), rgb(238, 160, 150, 0.75))
    ctx.fill(ellipse(hx + 2.6, hy + 1.6, 1.1, 0.7), rgb(238, 160, 150, 0.75))
    let mouth = CGMutablePath()
    mouth.move(to: pt(hx - 1.2, hy + 3.4)); mouth.addQuadCurve(to: pt(hx + 1.2, hy + 3.4), control: pt(hx, 4.1 + hy))
    ctx.stroke(mouth, rgb(186, 52, 62), 0.6)

    switch court {
    case .king:
        let beard = CGMutablePath()
        beard.move(to: pt(hx - 4.8, hy + 0.8))
        beard.addQuadCurve(to: pt(hx, hy + 10), control: pt(hx - 4.6, hy + 8.4))
        beard.addQuadCurve(to: pt(hx + 4.8, hy + 0.8), control: pt(hx + 4.6, hy + 8.4))
        beard.addQuadCurve(to: pt(hx, hy + 4.6), control: pt(hx + 3.4, hy + 4.6))
        beard.addQuadCurve(to: pt(hx - 4.8, hy + 0.8), control: pt(hx - 3.4, hy + 4.6))
        ctx.fillStroke(beard, p.hair, lineInk, ink)
        ctx.stroke(poly([(hx - 1.2, hy + 6.2), (hx - 0.6, hy + 8.4)], closed: false), lineInk, 0.25)
        ctx.stroke(poly([(hx + 1.2, hy + 6.2), (hx + 0.6, hy + 8.4)], closed: false), lineInk, 0.25)
        let tache = CGMutablePath()
        tache.move(to: pt(hx - 3.2, hy + 3.6)); tache.addQuadCurve(to: pt(hx, hy + 2.4), control: pt(hx - 1.6, hy + 2.1))
        tache.addQuadCurve(to: pt(hx + 3.2, hy + 3.6), control: pt(hx + 1.6, hy + 2.1))
        tache.addQuadCurve(to: pt(hx, hy + 3.2), control: pt(hx + 1.4, hy + 3.2))
        tache.addQuadCurve(to: pt(hx - 3.2, hy + 3.6), control: pt(hx - 1.4, hy + 3.2))
        ctx.fillStroke(tache, p.hair, lineInk, 0.3)
        // crown
        let crown = CGMutablePath()
        crown.move(to: pt(hx - 5.6, 7.6))
        crown.addLine(to: pt(hx - 6.4, 1.4)); crown.addLine(to: pt(hx - 3, 4.4))
        crown.addLine(to: pt(hx - 1.6, 0.4)); crown.addLine(to: pt(hx, 3.6))
        crown.addLine(to: pt(hx + 1.6, 0.4)); crown.addLine(to: pt(hx + 3, 4.4))
        crown.addLine(to: pt(hx + 6.4, 1.4)); crown.addLine(to: pt(hx + 5.6, 7.6))
        crown.closeSubpath()
        ctx.fillStroke(crown, gold, goldDark, ink)
        ctx.fillStroke(rrect(hx - 6, 6.1, 12, 2.3, 0.7), gold, goldDark, ink)
        for x: CGFloat in [-6.4, -1.6, 1.6, 6.4] { ctx.fillStroke(ellipse(hx + x, x.magnitude > 3 ? 1.4 : 0.4, 0.8, 0.8), gold, goldDark, 0.3) }
        ctx.fill(ellipse(hx, 7.25, 1.0, 0.8), rgb(40, 90, 190))
        ctx.fill(ellipse(hx - 3.6, 7.25, 0.7, 0.6), cardRed)
        ctx.fill(ellipse(hx + 3.6, 7.25, 0.7, 0.6), cardRed)
        handRight()
        ctx.fillStroke(ellipse(9.6, 29.2, 1.8, 1.6), skin, lineInk, 0.4)
    case .queen:
        let fringe = CGMutablePath()
        fringe.move(to: pt(hx - 4.8, hy - 2.2)); fringe.addQuadCurve(to: pt(hx + 4.8, hy - 2.2), control: pt(hx, hy - 9.8))
        fringe.addQuadCurve(to: pt(hx, hy - 4.2), control: pt(hx + 2.6, hy - 4.8))
        fringe.addQuadCurve(to: pt(hx - 4.8, hy - 2.2), control: pt(hx - 2.6, hy - 4.8))
        ctx.fillStroke(fringe, rgb(224, 176, 66), lineInk, 0.35)
        let tiara = CGMutablePath()
        tiara.move(to: pt(hx - 5, 6.4))
        tiara.addLine(to: pt(hx - 3.4, 2.6)); tiara.addLine(to: pt(hx - 1.6, 4.6))
        tiara.addLine(to: pt(hx, 0.6)); tiara.addLine(to: pt(hx + 1.6, 4.6))
        tiara.addLine(to: pt(hx + 3.4, 2.6)); tiara.addLine(to: pt(hx + 5, 6.4))
        tiara.addQuadCurve(to: pt(hx - 5, 6.4), control: pt(hx, 4.6))
        ctx.fillStroke(tiara, gold, goldDark, ink)
        ctx.fill(ellipse(hx, 3.4, 0.9, 0.9), cardRed)
        // a rose in the left hand, a fan of the suit in the right
        ctx.stroke(poly([(9.4, 29), (10.8, 22.6)], closed: false), rgb(40, 120, 50), 0.8)
        ctx.fill(ellipse(9.4, 25.6, 1.5, 0.7), rgb(60, 140, 60))
        let petal = suit == .hearts || suit == .diamonds ? rgb(250, 236, 120) : rgb(222, 52, 74)
        for i in 0..<5 {
            let a = CGFloat(i) * 2 * .pi / 5
            ctx.fillStroke(ellipse(10.8 + cos(a) * 1.45, 21.8 + sin(a) * 1.45, 1.35, 1.35), petal, lineInk, 0.25)
        }
        ctx.fill(ellipse(10.8, 21.8, 0.9, 0.9), gold)
        ctx.fillStroke(ellipse(9.6, 29.2, 1.8, 1.6), skin, lineInk, 0.4)
        drawPip(ctx, suit, 27.2, 24.6, 4.4, color: p.trim)
        handRight()
    case .jack:
        let cap = CGMutablePath()
        cap.move(to: pt(hx - 6.2, 8.4))
        cap.addQuadCurve(to: pt(hx + 7.4, 7.6), control: pt(hx - 2, -1.6))
        cap.addQuadCurve(to: pt(hx - 6.2, 8.4), control: pt(hx, 9.4))
        ctx.fillStroke(cap, p.panel, lineInk, ink)
        ctx.fillStroke(rrect(hx - 5.8, 6.8, 12.6, 1.9, 0.8), p.trim, lineInk, 0.35)
        let feather = CGMutablePath()
        feather.move(to: pt(hx + 4, 6)); feather.addQuadCurve(to: pt(32.5, 1), control: pt(hx + 9, -0.4))
        feather.addQuadCurve(to: pt(hx + 4.8, 7.4), control: pt(hx + 11, 6.2)); feather.closeSubpath()
        ctx.fillStroke(feather, rgb(250, 250, 244), lineInk, 0.4)
        ctx.stroke(poly([(hx + 4.4, 6.7), (32, 1.4)], closed: false), rgb(196, 196, 196), 0.3)
        // hands: one on the halberd, one at the belt holding a suit badge
        ctx.fillStroke(ellipse(5.4, 27.4, 1.9, 1.7), skin, lineInk, 0.4)
        drawPip(ctx, suit, 27.2, 24.4, 4.4, color: p.trim)
        handRight()
    }
}

func drawCourtCard(_ ctx: CGContext, rank: Int, suit: Suit) {
    cardBody(ctx)
    let court: Court = rank == 11 ? .jack : rank == 12 ? .queen : .king
    // the figure is drawn 34 wide and squeezed into a frame that clears the big indices
    let fx: CGFloat = 15, fy: CGFloat = 5, fw: CGFloat = 26, fh: CGFloat = 70
    let frame = CGRect(x: fx, y: fy, width: fw, height: fh)
    ctx.with {
        ctx.addRect(frame); ctx.clip()
        ctx.fill(CGPath(rect: frame, transform: nil), rgb(250, 244, 226))
        for flip in [false, true] {
            ctx.with {
                if flip { ctx.translateBy(x: fx + fw, y: fy + fh); ctx.rotate(by: .pi) }
                else { ctx.translateBy(x: fx, y: fy) }
                ctx.scaleBy(x: fw / 34, y: 1)
                drawHalfFigure(ctx, court, suit)
            }
        }
        ctx.stroke(poly([(fx, fy + fh / 2), (fx + fw, fy + fh / 2)], closed: false), lineInk, 0.5)
    }
    ctx.stroke(CGPath(rect: frame, transform: nil), suitColor(suit), 0.8)
    // a small suit mark inside the frame, as on classic courts
    drawPip(ctx, suit, fx + 4.2, fy + 4.6, 5.2)
    drawPip(ctx, suit, fx + fw - 4.2, fy + fh - 4.6, 5.2, flip: true)
    cornerIndex(ctx, rank: rank, suit: suit)
}

func drawStandardBack(_ ctx: CGContext) {
    cardBody(ctx, fill: rgb(250, 250, 246))
    let inner = rrect(3.2, 3.2, CGFloat(CW) - 6.4, CGFloat(CH) - 6.4, 2.6)
    ctx.fill(inner, rgb(28, 46, 104))
    ctx.with {
        ctx.addPath(inner); ctx.clip()
        // lattice
        let step: CGFloat = 5.2
        var x: CGFloat = -80
        while x < 140 {
            ctx.stroke(poly([(x, 0), (x + 80, 80)], closed: false), rgb(70, 100, 170), 0.55)
            ctx.stroke(poly([(x, 80), (x + 80, 0)], closed: false), rgb(70, 100, 170), 0.55)
            x += step
        }
        var y: CGFloat = 0
        var row = 0
        while y < 84 {
            var cx: CGFloat = row % 2 == 0 ? 0 : step / 2
            while cx < 60 { ctx.fill(ellipse(cx, y, 0.55, 0.55), rgb(212, 172, 84)); cx += step }
            y += step / 2; row += 1
        }
        // medallion
        let med = ellipse(28, 40, 11, 14)
        ctx.fillStroke(med, rgb(28, 46, 104), rgb(212, 172, 84), 1.1)
        ctx.stroke(ellipse(28, 40, 8.6, 11.6), rgb(212, 172, 84), 0.5)
        let star = CGMutablePath()
        for i in 0..<16 {
            let a = CGFloat(i) * .pi / 8 - .pi / 2
            let r: CGFloat = i % 2 == 0 ? 7.2 : 3.0
            let p = pt(28 + cos(a) * r * 0.8, 40 + sin(a) * r)
            if i == 0 { star.move(to: p) } else { star.addLine(to: p) }
        }
        star.closeSubpath()
        ctx.fill(star, rgb(232, 190, 92))
        ctx.fill(ellipse(28, 40, 1.6, 1.6), rgb(200, 40, 46))
    }
    ctx.stroke(rrect(4.4, 4.4, CGFloat(CW) - 8.8, CGFloat(CH) - 8.8, 2), rgb(212, 172, 84), 0.6)
}

// MARK: - Colour-matching deck

let UW = 50, UH = 72
let unoColors = [rgb(214, 36, 46), rgb(244, 190, 28), rgb(36, 158, 76), rgb(30, 98, 204)]
let unoDark = rgb(20, 20, 24)

enum UnoMark { case number(Int), skip, reverse, drawTwo, shift, wild, wildFour }

func unoSymbol(_ ctx: CGContext, _ mark: UnoMark, cx: CGFloat, cy: CGFloat, size: CGFloat,
               fill: CGColor, outline: CGColor) {
    let lw = size * 0.09
    switch mark {
    case .number(let n):
        drawText(ctx, "\(n)", font: "Futura-CondensedExtraBold", size: size, cx: cx, cy: cy, color: fill,
                 outline: outline, outlineWidth: size * 0.16, italic: 0.12)
        if n == 6 || n == 9 {
            ctx.fillStroke(rrect(cx - size * 0.2, cy + size * 0.36, size * 0.3, size * 0.07, size * 0.03), fill, outline, size * 0.05)
        }
    case .skip:
        // a bold ring with a bar through it
        let r = size * 0.33
        let bar = poly([(cx - r * 0.72, cy + r * 0.72), (cx + r * 0.72, cy - r * 0.72)], closed: false)
        ctx.stroke(ellipse(cx, cy, r, r), outline, lw * 3.4)
        ctx.stroke(bar, outline, lw * 3.4)
        ctx.stroke(ellipse(cx, cy, r, r), fill, lw * 1.9)
        ctx.stroke(bar, fill, lw * 1.9)
    case .reverse:
        // two thick arrows on parallel diagonals, pointing opposite ways
        let s = size
        let arrow = poly([(-0.06 * s, 0.27 * s), (-0.06 * s, -0.04 * s), (-0.15 * s, -0.04 * s), (0, -0.28 * s),
                          (0.15 * s, -0.04 * s), (0.06 * s, -0.04 * s), (0.06 * s, 0.27 * s)])
        for flip in [false, true] {
            ctx.with {
                ctx.translateBy(x: cx, y: cy)
                ctx.rotate(by: .pi / 4 + (flip ? .pi : 0))
                ctx.translateBy(x: -0.19 * s, y: 0)
                ctx.fillStroke(arrow, fill, outline, lw * 0.6)
            }
        }
    case .drawTwo:
        // two cards, one laid over the other
        let w = size * 0.34, h = size * 0.5
        for d in [(-0.09, -0.08), (0.09, 0.08)] as [(CGFloat, CGFloat)] {
            let card = rrect(cx + d.0 * size - w / 2, cy + d.1 * size - h / 2, w, h, size * 0.05)
            ctx.fillStroke(card, fill, outline, lw * 0.7)
        }
    case .shift:
        // a curved arrow around a dot: change the colour
        let r = size * 0.3
        let arc = CGMutablePath()
        arc.addArc(center: pt(cx, cy), radius: r, startAngle: -.pi * 0.15, endAngle: .pi * 1.45, clockwise: false)
        ctx.stroke(arc, outline, lw * 2.6)
        ctx.stroke(arc, fill, lw * 1.3)
        let tip = pt(cx + cos(-.pi * 0.15) * r, cy + sin(-.pi * 0.15) * r)
        let head = poly([(tip.x - size * 0.16, tip.y - size * 0.02), (tip.x + size * 0.14, tip.y - size * 0.06),
                         (tip.x + size * 0.02, tip.y + size * 0.2)])
        ctx.fillStroke(head, fill, outline, lw * 0.8)
        ctx.fillStroke(ellipse(cx, cy, size * 0.1, size * 0.1), fill, outline, lw * 0.7)
    case .wild, .wildFour:
        let rx = size * 0.34, ry = size * 0.46
        ctx.with {
            ctx.translateBy(x: cx, y: cy)
            ctx.rotate(by: 0.5)
            let oval = ellipse(0, 0, rx, ry)
            ctx.with {
                ctx.addPath(oval); ctx.clip()
                let quads = [(-1, -1), (1, -1), (1, 1), (-1, 1)]
                for (i, q) in quads.enumerated() {
                    ctx.fill(CGPath(rect: CGRect(x: q.0 < 0 ? -rx : 0, y: q.1 < 0 ? -ry : 0, width: rx, height: ry),
                                    transform: nil), unoColors[i])
                }
            }
            ctx.stroke(oval, rgb(255, 255, 255), lw)
        }
        if case .wildFour = mark {
            // four little cards, one of each colour, in a fan
            let w = size * 0.27, h = size * 0.4
            for (i, d) in [(-0.2, -0.12), (-0.07, -0.04), (0.06, 0.04), (0.19, 0.12)].enumerated() {
                let card = rrect(cx + CGFloat(d.0) * size - w / 2, cy + CGFloat(d.1) * size - h / 2, w, h,
                                 size * 0.035)
                ctx.fillStroke(card, unoColors[(i + 1) % 4], unoDark, lw * 0.8)
            }
        }
    }
}

func unoCorner(_ mark: UnoMark) -> String? {
    switch mark {
    case .number(let n): return "\(n)"
    case .drawTwo: return "+2"
    case .wildFour: return "+4"
    default: return nil
    }
}

func drawUnoCard(_ ctx: CGContext, color: Int?, mark: UnoMark) {
    let body = rrect(0.6, 0.6, CGFloat(UW) - 1.2, CGFloat(UH) - 1.2, 4.4)
    ctx.fillStroke(body, rgb(252, 252, 250), cardEdge, 0.8)
    let face = color.map { unoColors[$0] } ?? unoDark
    let inner = rrect(3, 3, CGFloat(UW) - 6, CGFloat(UH) - 6, 3)
    ctx.fill(inner, face)
    ctx.with {
        ctx.addPath(inner); ctx.clip()
        ctx.with {
            ctx.translateBy(x: CGFloat(UW) / 2, y: CGFloat(UH) / 2)
            ctx.rotate(by: 0.55)
            ctx.fill(ellipse(0, 0, 17, 29), color == nil ? unoDark : rgb(255, 255, 255))
            if color == nil { ctx.stroke(ellipse(0, 0, 17, 29), rgb(255, 255, 255), 1.2) }
        }
    }
    let centre = color.map { unoColors[$0] } ?? rgb(255, 255, 255)
    unoSymbol(ctx, mark, cx: CGFloat(UW) / 2, cy: CGFloat(UH) / 2, size: 30, fill: centre, outline: unoDark)
    for flip in [false, true] {
        ctx.with {
            if flip { ctx.translateBy(x: CGFloat(UW), y: CGFloat(UH)); ctx.rotate(by: .pi) }
            if let text = unoCorner(mark) {
                drawText(ctx, text, font: "Futura-CondensedExtraBold", size: 17.5, cx: 10.2, cy: 12.6,
                         color: rgb(255, 255, 255), outline: unoDark, outlineWidth: 1.6, italic: 0.12)
            } else {
                unoSymbol(ctx, mark, cx: 10.4, cy: 12.4, size: 16, fill: rgb(255, 255, 255), outline: unoDark)
            }
        }
    }
}

func drawUnoBack(_ ctx: CGContext) {
    let body = rrect(0.6, 0.6, CGFloat(UW) - 1.2, CGFloat(UH) - 1.2, 4.4)
    ctx.fillStroke(body, rgb(252, 252, 250), cardEdge, 0.8)
    let inner = rrect(3, 3, CGFloat(UW) - 6, CGFloat(UH) - 6, 3)
    ctx.fill(inner, unoDark)
    ctx.with {
        ctx.translateBy(x: CGFloat(UW) / 2, y: CGFloat(UH) / 2)
        ctx.rotate(by: 0.55)
        ctx.fillStroke(ellipse(0, 0, 16, 27), rgb(214, 36, 46), rgb(255, 255, 255), 1.0)
        ctx.rotate(by: -0.55)
        // four coloured diamonds around a white centre
        for i in 0..<4 {
            let a = CGFloat(i) * .pi / 2 - .pi / 2
            ctx.with {
                ctx.translateBy(x: cos(a) * 6.5, y: sin(a) * 6.5)
                ctx.rotate(by: a + .pi / 2)
                ctx.fillStroke(poly([(0, -4.5), (2.6, 0), (0, 4.5), (-2.6, 0)]), unoColors[i], unoDark, 0.5)
            }
        }
        ctx.fillStroke(ellipse(0, 0, 2.4, 2.4), rgb(255, 255, 255), unoDark, 0.5)
    }
}

// MARK: - Shadow

func shadowPixels(_ w: Int, _ h: Int, margin: Double) -> [UInt8] {
    // black, opaque inside a rounded rect inset by `margin`, fading to clear at the tile edge
    var out = [UInt8](repeating: 0, count: w * h * 4)
    let r = 4.0
    for y in 0..<h {
        for x in 0..<w {
            let px = Double(x) + 0.5, py = Double(y) + 0.5
            let qx = max(abs(px - Double(w) / 2) - (Double(w) / 2 - margin - r), 0)
            let qy = max(abs(py - Double(h) / 2) - (Double(h) / 2 - margin - r), 0)
            let d = (qx * qx + qy * qy).squareRoot() - r // < 0 inside the core
            let t = max(0, min(1, 1 - d / (margin - 0.5)))
            let a = d <= 0 ? 1.0 : t * t * (3 - 2 * t)
            out[(y * w + x) * 4 + 3] = UInt8((a * 255).rounded())
        }
    }
    return out
}

// MARK: - Atlas building and palette

struct Atlas {
    let width = 512, height = 512
    var rgba = [UInt8](repeating: 0, count: 512 * 512 * 4)
    var shadow = [Bool](repeating: false, count: 512 * 512)
    mutating func place(_ px: [UInt8], w: Int, h: Int, x0: Int, y0: Int, isShadow: Bool = false) {
        for y in 0..<h {
            for x in 0..<w {
                let o = ((y0 + y) * width + x0 + x)
                for c in 0..<4 { rgba[o * 4 + c] = px[(y * w + x) * 4 + c] }
                shadow[o] = isShadow
            }
        }
    }
}

struct Box { var colors: [(UInt32, Int)] }

func channel(_ c: UInt32, _ i: Int) -> Int { Int((c >> (UInt32(i) * 8)) & 255) }

func medianCut(_ counts: [UInt32: Int], boxes target: Int) -> [UInt32] {
    var boxes = [Box(colors: counts.map { ($0.key, $0.value) })]
    while boxes.count < target {
        // split the box with the largest weighted range
        var best = -1, bestScore = 0, bestChannel = 0
        for (i, b) in boxes.enumerated() where b.colors.count > 1 {
            var weight = 0
            for c in b.colors { weight += c.1 }
            for ch in 0..<4 {
                var lo = 255, hi = 0
                for c in b.colors { let v = channel(c.0, ch); lo = min(lo, v); hi = max(hi, v) }
                let score = (hi - lo) * Int(Double(weight).squareRoot()) * (ch == 3 ? 2 : 1)
                if score > bestScore { bestScore = score; best = i; bestChannel = ch }
            }
        }
        if best < 0 { break }
        var colors = boxes[best].colors
        colors.sort { channel($0.0, bestChannel) < channel($1.0, bestChannel) }
        let total = colors.reduce(0) { $0 + $1.1 }
        var acc = 0, cut = 1
        for (i, c) in colors.enumerated() { acc += c.1; if acc * 2 >= total { cut = max(1, min(colors.count - 1, i + 1)); break } }
        boxes[best] = Box(colors: Array(colors[..<cut]))
        boxes.append(Box(colors: Array(colors[cut...])))
    }
    return boxes.map { b in
        var acc = [Int](repeating: 0, count: 4); var n = 0
        for c in b.colors { for ch in 0..<4 { acc[ch] += channel(c.0, ch) * c.1 }; n += c.1 }
        var out: UInt32 = 0
        for ch in 0..<4 { out |= UInt32((acc[ch] + n / 2) / max(n, 1)) << (UInt32(ch) * 8) }
        return out
    }
}

/// Quantise to 256 entries: 0 is clear, 1...31 are white at rising alpha (shadows and glows), the rest come from median cut.
func quantise(_ atlas: Atlas) -> ([UInt8], [UInt32]) {
    var counts: [UInt32: Int] = [:]
    let n = atlas.width * atlas.height
    func pack(_ i: Int) -> UInt32 {
        UInt32(atlas.rgba[i * 4]) | UInt32(atlas.rgba[i * 4 + 1]) << 8 | UInt32(atlas.rgba[i * 4 + 2]) << 16 |
            UInt32(atlas.rgba[i * 4 + 3]) << 24
    }
    for i in 0..<n where !atlas.shadow[i] && atlas.rgba[i * 4 + 3] > 0 { counts[pack(i), default: 0] += 1 }
    var palette = [UInt32](repeating: 0, count: 256)
    palette[0] = 0x00f0f8fb // paper colour, fully clear, so filtering fades edges to paper rather than black
    for k in 1..<32 { palette[k] = UInt32(k * 255 / 31) << 24 | 0xffffff } // white: tinted by the vertex colour
    let cut = medianCut(counts, boxes: 224)
    for (i, c) in cut.enumerated() { palette[32 + i] = c }
    var cache: [UInt32: UInt8] = [:]
    func nearest(_ c: UInt32) -> UInt8 {
        if let hit = cache[c] { return hit }
        var best = 32, bestD = Int.max
        for k in 32..<(32 + cut.count) {
            var d = 0
            for ch in 0..<4 { let e = channel(c, ch) - channel(palette[k], ch); d += e * e * (ch == 3 ? 3 : 1) }
            if d < bestD { bestD = d; best = k }
        }
        cache[c] = UInt8(best)
        return UInt8(best)
    }
    // Floyd-Steinberg on opaque pixels only
    var err = [[Double]](repeating: [0, 0, 0], count: n)
    var index = [UInt8](repeating: 0, count: n)
    for y in 0..<atlas.height {
        for x in 0..<atlas.width {
            let i = y * atlas.width + x
            let a = Int(atlas.rgba[i * 4 + 3])
            if atlas.shadow[i] { index[i] = a == 0 ? 0 : UInt8(max(1, (a * 31 + 127) / 255)); continue }
            if a == 0 { index[i] = 0; continue }
            if a < 255 { index[i] = nearest(pack(i)); continue }
            var want = [Double](repeating: 0, count: 3)
            var c: UInt32 = 0xff000000
            for ch in 0..<3 {
                want[ch] = Double(atlas.rgba[i * 4 + ch]) + err[i][ch] * 0.75
                c |= UInt32(max(0, min(255, Int(want[ch].rounded())))) << (UInt32(ch) * 8)
            }
            let k = nearest(c)
            index[i] = k
            for ch in 0..<3 {
                let e = want[ch] - Double(channel(palette[Int(k)], ch))
                func spread(_ dx: Int, _ dy: Int, _ f: Double) {
                    let xx = x + dx, yy = y + dy
                    guard xx >= 0, xx < atlas.width, yy < atlas.height else { return }
                    let j = yy * atlas.width + xx
                    if atlas.rgba[j * 4 + 3] == 255 && !atlas.shadow[j] { err[j][ch] += e * f }
                }
                spread(1, 0, 7.0 / 16); spread(-1, 1, 3.0 / 16); spread(0, 1, 5.0 / 16); spread(1, 1, 1.0 / 16)
            }
        }
    }
    return (index, palette)
}

func writePNG(_ rgba: [UInt8], _ w: Int, _ h: Int, _ path: String, scale: Int = 1) {
    var big = [UInt8](repeating: 0, count: w * scale * h * scale * 4)
    for y in 0..<(h * scale) {
        for x in 0..<(w * scale) {
            let s = ((y / scale) * w + x / scale) * 4, d = (y * w * scale + x) * 4
            // composite on a mid grey so clear areas show
            let a = Int(rgba[s + 3])
            for c in 0..<3 { big[d + c] = UInt8((Int(rgba[s + c]) * a + 96 * (255 - a)) / 255) }
            big[d + 3] = 255
        }
    }
    let ctx = CGContext(data: &big, width: w * scale, height: h * scale, bitsPerComponent: 8,
                        bytesPerRow: w * scale * 4, space: CGColorSpace(name: CGColorSpace.sRGB)!,
                        bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue)!
    let dst = CGImageDestinationCreateWithURL(URL(fileURLWithPath: path) as CFURL,
                                              UTType.png.identifier as CFString, 1, nil)!
    CGImageDestinationAddImage(dst, ctx.makeImage()!, nil)
    CGImageDestinationFinalize(dst)
}

func save(_ bytes: [UInt8], _ name: String) {
    try! Data(bytes).write(to: URL(fileURLWithPath: outDir + "/" + name))
}

func emit(_ atlas: Atlas, name: String) {
    let (index, palette) = quantise(atlas)
    save(index, name + ".idx")
    var pal = [UInt8]()
    for c in palette { for ch in 0..<4 { pal.append(UInt8(channel(c, ch))) } }
    save(pal, name + ".pal")
    if let dir = previewDir {
        var rgba = [UInt8](repeating: 0, count: index.count * 4)
        for (i, k) in index.enumerated() { for ch in 0..<4 { rgba[i * 4 + ch] = UInt8(channel(palette[Int(k)], ch)) } }
        writePNG(rgba, atlas.width, atlas.height, dir + "/" + name + "_quantised.png", scale: 2)
        writePNG(atlas.rgba, atlas.width, atlas.height, dir + "/" + name + "_source.png", scale: 2)
    }
}

// MARK: - Wood

func hash(_ x: Int, _ y: Int, _ seed: Int) -> Double {
    var h = UInt32(truncatingIfNeeded: x &* 374761393 &+ y &* 668265263 &+ seed &* 2147483647)
    h = (h ^ (h >> 13)) &* 1274126177
    h ^= h >> 16
    return Double(h & 0xffff) / 65535.0
}
func valueNoise(_ x: Double, _ y: Double, _ seed: Int, wrapX: Int, wrapY: Int) -> Double {
    let x0 = Int(floor(x)), y0 = Int(floor(y))
    let fx = x - floor(x), fy = y - floor(y)
    func h(_ i: Int, _ j: Int) -> Double { hash(((i % wrapX) + wrapX) % wrapX, ((j % wrapY) + wrapY) % wrapY, seed) }
    let sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy)
    let a = h(x0, y0) + (h(x0 + 1, y0) - h(x0, y0)) * sx
    let b = h(x0, y0 + 1) + (h(x0 + 1, y0 + 1) - h(x0, y0 + 1)) * sx
    return a + (b - a) * sy
}

/// Planks running along x, tiling in both directions.
func woodTexture(size: Int, planks: Int, light: (Double, Double, Double), dark: (Double, Double, Double),
                 seed: Int) -> [UInt16] {
    var out = [UInt16](repeating: 0, count: size * size)
    let plankH = size / planks
    for y in 0..<size {
        let plank = y / plankH
        let shade = 0.86 + 0.22 * hash(plank, 7, seed)
        let offset = Double(plank) * 37.0
        for x in 0..<size {
            let u = Double(x) / Double(size), v = Double(y % plankH) / Double(plankH)
            // grain: stretched noise along the plank, a few octaves
            var n = 0.0, amp = 0.5, fx = 4.0, fy = 3.0
            for o in 0..<4 {
                n += amp * valueNoise((u * fx + offset), v * fy + Double(plank * 5), seed + o,
                                      wrapX: Int(fx), wrapY: 1 << 20)
                amp *= 0.5; fx *= 2; fy *= 2.2
            }
            let rings = 0.5 + 0.5 * sin((v * 6.0 + n * 7.0 + Double(plank)) * .pi)
            var t = 0.55 * rings + 0.45 * n
            t = pow(max(0, min(1, t)), 1.3)
            var c = (light.0 + (dark.0 - light.0) * t, light.1 + (dark.1 - light.1) * t,
                     light.2 + (dark.2 - light.2) * t)
            c = (c.0 * shade, c.1 * shade, c.2 * shade)
            // gap between planks
            let edge = min(y % plankH, plankH - 1 - y % plankH)
            if edge == 0 { c = (c.0 * 0.55, c.1 * 0.55, c.2 * 0.55) }
            else if edge == 1 { c = (c.0 * 0.85, c.1 * 0.85, c.2 * 0.85) }
            let r = Int(max(0, min(255, c.0))), g = Int(max(0, min(255, c.1))), b = Int(max(0, min(255, c.2)))
            // ordered dither before dropping to 565
            let d = [[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]][y & 3][x & 3]
            let rr = min(255, r + d / 2), gg = min(255, g + d / 4), bb = min(255, b + d / 2)
            out[y * size + x] = UInt16(rr >> 3) | UInt16(gg >> 2) << 5 | UInt16(bb >> 3) << 11
        }
    }
    return out
}

func save565(_ px: [UInt16], _ name: String, size: Int) {
    var bytes = [UInt8]()
    for p in px { bytes.append(UInt8(p & 255)); bytes.append(UInt8(p >> 8)) }
    save(bytes, name + ".565")
    if let dir = previewDir {
        var rgba = [UInt8]()
        for p in px {
            rgba += [UInt8((p & 31) << 3), UInt8(((p >> 5) & 63) << 2), UInt8((p >> 11) << 3), 255]
        }
        writePNG(rgba, size, size, dir + "/" + name + ".png", scale: 2)
    }
}

// MARK: - Main

try? FileManager.default.createDirectory(atPath: outDir, withIntermediateDirectories: true)

// Standard deck: 9 x 6 tiles of 56 x 80 with a 1-texel gap. Tiles 0-51 are
// cards (suit * 13 + rank - 1, suits spades, hearts, diamonds, clubs), 52 is
// the back and 53 the shadow.
var standard = Atlas()
for tile in 0..<54 {
    let x0 = (tile % 9) * (CW + 1), y0 = (tile / 9) * (CH + 1)
    if tile == 53 {
        standard.place(shadowPixels(CW, CH, margin: 8), w: CW, h: CH, x0: x0, y0: y0, isShadow: true)
        continue
    }
    let canvas = Canvas(units: CW, CH)
    if tile == 52 { drawStandardBack(canvas.ctx) }
    else {
        let suit = Suit(rawValue: tile / 13)!, rank = tile % 13 + 1
        if rank >= 11 { drawCourtCard(canvas.ctx, rank: rank, suit: suit) }
        else { drawNumberCard(canvas.ctx, rank: rank, suit: suit) }
    }
    standard.place(canvas.pixels(), w: CW, h: CH, x0: x0, y0: y0)
}
emit(standard, name: "standard")

// Colour deck: 10 x 7 tiles of 50 x 72. Tiles: colour * 14 + kind (0-9,
// skip, reverse, draw two, shift), 56 wild, 57 wild draw four, 58 back,
// 59 shadow.
var color = Atlas()
for tile in 0..<60 {
    let x0 = (tile % 10) * (UW + 1), y0 = (tile / 10) * (UH + 1)
    if tile == 59 {
        color.place(shadowPixels(UW, UH, margin: 7), w: UW, h: UH, x0: x0, y0: y0, isShadow: true)
        continue
    }
    let canvas = Canvas(units: UW, UH)
    if tile == 58 { drawUnoBack(canvas.ctx) }
    else if tile == 56 { drawUnoCard(canvas.ctx, color: nil, mark: .wild) }
    else if tile == 57 { drawUnoCard(canvas.ctx, color: nil, mark: .wildFour) }
    else {
        let kind = tile % 14
        let mark: UnoMark = kind < 10 ? .number(kind) : [UnoMark.skip, .reverse, .drawTwo, .shift][kind - 10]
        drawUnoCard(canvas.ctx, color: tile / 14, mark: mark)
    }
    color.place(canvas.pixels(), w: UW, h: UH, x0: x0, y0: y0)
}
emit(color, name: "color")

save565(woodTexture(size: 256, planks: 8, light: (204, 158, 104), dark: (150, 100, 58), seed: 11), "table_wood", size: 256)
save565(woodTexture(size: 128, planks: 4, light: (120, 82, 52), dark: (78, 50, 30), seed: 29), "room_wood", size: 128)

// a few cards at a large size, to judge the drawing
if let dir = previewDir {
    var sheet = [UInt8](repeating: 0, count: CW * 6 * CH * 4)
    let picks: [(Int, Int)] = [(13, 0), (12, 1), (11, 2), (10, 3), (1, 0), (7, 1)]
    for (i, pick) in picks.enumerated() {
        let canvas = Canvas(units: CW, CH)
        let suit = Suit(rawValue: pick.1)!
        if pick.0 >= 11 { drawCourtCard(canvas.ctx, rank: pick.0, suit: suit) }
        else { drawNumberCard(canvas.ctx, rank: pick.0, suit: suit) }
        let px = canvas.pixels()
        for y in 0..<CH { for x in 0..<CW { for c in 0..<4 { sheet[((y * CW * 6) + i * CW + x) * 4 + c] = px[(y * CW + x) * 4 + c] } } }
    }
    writePNG(sheet, CW * 6, CH, dir + "/standard_actual_size.png", scale: 1)
    writePNG(sheet, CW * 6, CH, dir + "/standard_zoom.png", scale: 4)
    // the vector drawing itself, before it is reduced to texels
    for (i, pick) in picks.prefix(3).enumerated() {
        let canvas = Canvas(units: CW, CH)
        drawCourtCard(canvas.ctx, rank: pick.0, suit: Suit(rawValue: pick.1)!)
        let dst = CGImageDestinationCreateWithURL(URL(fileURLWithPath: dir + "/court_hires_\(i).png") as CFURL,
                                                  UTType.png.identifier as CFString, 1, nil)!
        CGImageDestinationAddImage(dst, canvas.ctx.makeImage()!, nil)
        CGImageDestinationFinalize(dst)
    }
}
print("card art written to \(outDir)")

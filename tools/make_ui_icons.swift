// Draws the button prompt icons as antialiased coverage masks.
//
//   swift tools/make_ui_icons.swift > src/ui_icon_data.h
//
// Each icon is built from layers (a rim, a fill, a symbol...) that draw.c
// tints and stacks, so one mask serves every colour. Coverage is 4 bits a
// pixel, two pixels a byte, high nibble first, as in ui_font_data.h.
import Foundation
import CoreGraphics
import CoreText

let SS = 8

func mask(_ w: Int, _ h: Int, _ draw: (CGContext, CGFloat) -> Void) -> [UInt8] {
    let ctx = CGContext(data: nil, width: w * SS, height: h * SS, bitsPerComponent: 8, bytesPerRow: w * SS,
                        space: CGColorSpaceCreateDeviceGray(), bitmapInfo: CGImageAlphaInfo.none.rawValue)!
    ctx.translateBy(x: 0, y: CGFloat(h * SS))
    ctx.scaleBy(x: CGFloat(SS), y: -CGFloat(SS))
    ctx.setFillColor(gray: 1, alpha: 1)
    ctx.setStrokeColor(gray: 1, alpha: 1)
    ctx.setLineCap(.round)
    ctx.setLineJoin(.round)
    draw(ctx, CGFloat(min(w, h)))
    let data = ctx.data!.assumingMemoryBound(to: UInt8.self)
    var out = [UInt8]()
    for y in 0..<h {
        for x in 0..<w {
            var sum = 0
            for dy in 0..<SS { for dx in 0..<SS { sum += Int(data[(y * SS + dy) * w * SS + x * SS + dx]) } }
            out.append(UInt8((sum / (SS * SS) * 15 + 127) / 255))
        }
    }
    return out
}

func disc(_ c: CGContext, _ cx: CGFloat, _ cy: CGFloat, _ r: CGFloat) {
    c.fillEllipse(in: CGRect(x: cx - r, y: cy - r, width: 2 * r, height: 2 * r))
}

func rounded(_ c: CGContext, _ r: CGRect, _ radius: CGFloat) {
    c.addPath(CGPath(roundedRect: r, cornerWidth: radius, cornerHeight: radius, transform: nil))
    c.fillPath()
}

func letter(_ c: CGContext, _ text: String, _ size: CGFloat, _ cx: CGFloat, _ cy: CGFloat) {
    let font = CTFontCreateWithName("HelveticaNeue-Bold" as CFString, size, nil)
    let white = CGColor(gray: 1, alpha: 1)
    let s = NSAttributedString(string: text, attributes: [
        NSAttributedString.Key(kCTFontAttributeName as String): font,
        NSAttributedString.Key(kCTForegroundColorAttributeName as String): white])
    let line = CTLineCreateWithAttributedString(s)
    let b = CTLineGetBoundsWithOptions(line, .useGlyphPathBounds)
    c.saveGState()
    c.translateBy(x: cx, y: cy)
    c.scaleBy(x: 1, y: -1)
    c.textPosition = CGPoint(x: -b.midX, y: -b.midY)
    CTLineDraw(line, c)
    c.restoreGState()
}

struct Icon { let name: String; let w: Int; let h: Int; let pixels: [UInt8] }
var icons: [Icon] = []

for (prefix, s) in [("S", 14), ("L", 24)] {
    let f = CGFloat(s), c = f / 2
    let line: CGFloat = s < 20 ? 1.5 : 2.4
    let rim: CGFloat = s < 20 ? 1.0 : 1.4
    func add(_ name: String, _ w: Int, _ h: Int, _ draw: @escaping (CGContext, CGFloat) -> Void) {
        icons.append(Icon(name: "ICON_\(prefix)_\(name)", w: w, h: h, pixels: mask(w, h, draw)))
    }
    // face buttons: a disc with a rim, and the symbol
    add("FACE_RIM", s, s) { ctx, _ in disc(ctx, c, c, c - 0.2) }
    add("FACE_FILL", s, s) { ctx, _ in disc(ctx, c, c, c - 0.2 - rim) }
    add("CROSS", s, s) { ctx, _ in
        let a = f * 0.21
        ctx.setLineWidth(line)
        ctx.move(to: CGPoint(x: c - a, y: c - a)); ctx.addLine(to: CGPoint(x: c + a, y: c + a))
        ctx.move(to: CGPoint(x: c + a, y: c - a)); ctx.addLine(to: CGPoint(x: c - a, y: c + a))
        ctx.strokePath()
    }
    add("CIRCLE", s, s) { ctx, _ in
        let r = f * 0.22
        ctx.setLineWidth(line)
        ctx.strokeEllipse(in: CGRect(x: c - r, y: c - r, width: 2 * r, height: 2 * r))
    }
    add("SQUARE", s, s) { ctx, _ in
        let a = f * 0.2
        ctx.setLineWidth(line * 0.95)
        ctx.stroke(CGRect(x: c - a, y: c - a, width: 2 * a, height: 2 * a))
    }
    add("TRIANGLE", s, s) { ctx, _ in
        let r = f * 0.25
        ctx.setLineWidth(line * 0.95)
        ctx.move(to: CGPoint(x: c, y: c - r))
        ctx.addLine(to: CGPoint(x: c + r * 0.92, y: c + r * 0.6))
        ctx.addLine(to: CGPoint(x: c - r * 0.92, y: c + r * 0.6))
        ctx.closePath()
        ctx.strokePath()
    }
    // d-pad: the cross, a mark on each arm, and each arm on its own for highlights
    let arm = f * 0.36, edge: CGFloat = 0.3
    add("DPAD", s, s) { ctx, _ in
        rounded(ctx, CGRect(x: c - arm / 2, y: edge, width: arm, height: f - 2 * edge), f * 0.08)
        rounded(ctx, CGRect(x: edge, y: c - arm / 2, width: f - 2 * edge, height: arm), f * 0.08)
    }
    add("DPAD_MARKS", s, s) { ctx, _ in
        let t = f * 0.09, out = f * 0.36
        for (dx, dy) in [(-1.0, 0.0), (1.0, 0.0), (0.0, -1.0), (0.0, 1.0)] as [(CGFloat, CGFloat)] {
            let tip = CGPoint(x: c + dx * (out + t), y: c + dy * (out + t))
            let base = CGPoint(x: c + dx * out * 0.62, y: c + dy * out * 0.62)
            ctx.move(to: tip)
            ctx.addLine(to: CGPoint(x: base.x + dy * t * 1.1, y: base.y + dx * t * 1.1))
            ctx.addLine(to: CGPoint(x: base.x - dy * t * 1.1, y: base.y - dx * t * 1.1))
            ctx.closePath()
        }
        ctx.fillPath()
    }
    let armRects: [(String, CGRect)] = [
        ("ARM_LEFT", CGRect(x: edge, y: c - arm / 2, width: c - edge - arm * 0.15, height: arm)),
        ("ARM_RIGHT", CGRect(x: c + arm * 0.15, y: c - arm / 2, width: c - edge - arm * 0.15, height: arm)),
        ("ARM_UP", CGRect(x: c - arm / 2, y: edge, width: arm, height: c - edge - arm * 0.15)),
        ("ARM_DOWN", CGRect(x: c - arm / 2, y: c + arm * 0.15, width: arm, height: c - edge - arm * 0.15)),
    ]
    for (name, r) in armRects { add(name, s, s) { ctx, _ in rounded(ctx, r, f * 0.08) } }
    // analog stick: a well and a cap
    add("STICK", s, s) { ctx, _ in disc(ctx, c, c, c - 0.2) }
    add("STICK_CAP", s, s) { ctx, _ in
        disc(ctx, c, c - f * 0.04, f * 0.3)
    }
    // shoulder buttons, wider than tall
    let sw = s < 20 ? 19 : 32
    let sf = CGFloat(sw)
    func shoulder(_ ctx: CGContext, _ inset: CGFloat) {
        let r = CGRect(x: 0.2 + inset, y: 1 + inset, width: sf - 0.4 - 2 * inset, height: f - 1.4 - 2 * inset)
        rounded(ctx, r, f * 0.3 - inset)
    }
    add("SHOULDER_RIM", sw, s) { ctx, _ in shoulder(ctx, 0) }
    add("SHOULDER_FILL", sw, s) { ctx, _ in shoulder(ctx, rim) }
    add("LETTER_L", sw, s) { ctx, _ in letter(ctx, "L", f * 0.56, sf / 2, c + 0.35) }
    add("LETTER_R", sw, s) { ctx, _ in letter(ctx, "R", f * 0.56, sf / 2, c + 0.35) }
    // START: a pill the label sits in
    let pw = s < 20 ? 40 : 64
    let pf = CGFloat(pw)
    add("PILL_RIM", pw, s) { ctx, _ in rounded(ctx, CGRect(x: 0.2, y: 0.6, width: pf - 0.4, height: f - 1.2), (f - 1.2) / 2) }
    add("PILL_FILL", pw, s) { ctx, _ in
        rounded(ctx, CGRect(x: 0.2 + rim, y: 0.6 + rim, width: pf - 0.4 - 2 * rim, height: f - 1.2 - 2 * rim),
                (f - 1.2) / 2 - rim)
    }
}

var out = "/* Generated by tools/make_ui_icons.swift. Do not edit. */\n"
out += "typedef struct { uint8_t width, height; uint16_t offset; } UiIconMask;\n"
out += "enum {\n"
for (i, icon) in icons.enumerated() { out += "    \(icon.name) = \(i),\n" }
out += "    ICON_COUNT = \(icons.count)\n};\n"
var bytes = [UInt8]()
var entries = [String]()
for icon in icons {
    entries.append("    {\(icon.w), \(icon.h), \(bytes.count)}")
    var px = icon.pixels
    if px.count % 2 == 1 { px.append(0) }
    for i in stride(from: 0, to: px.count, by: 2) { bytes.append(px[i] << 4 | px[i + 1]) }
}
out += "static const UiIconMask ui_icon_masks[ICON_COUNT] = {\n" + entries.joined(separator: ",\n") + "\n};\n"
out += "static const uint8_t ui_icon_coverage[\(bytes.count)] = {\n"
for i in stride(from: 0, to: bytes.count, by: 16) {
    out += "    " + bytes[i..<min(i + 16, bytes.count)].map { String(format: "0x%02x", $0) }.joined(separator: ", ") + ",\n"
}
out += "};\n"
print(out, terminator: "")

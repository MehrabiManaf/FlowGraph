# Graphics

Graphics adds still-image and drawing nodes to Flow Script and Form Logic. It runs on the CPU without opening a window. The same **Image** and **Painter** types are available in Core even when Graphics is absent.

## Try it

Run `flow FlowGUI/examples/DrawBadge.flow` from the repository root. This writes or replaces `Badge.png` in the working directory. Open [Signal Board](../../FlowGUI/examples/SignalBoard.flowui) in FlowStudio to compare an interactive Canvas and a rendered Image View.

To annotate a photograph, connect **Load Image → Begin Drawing → Draw Line → End Drawing → Save Image** in execution order.

1. Give **Load Image** a path. Connect its Image to the Target on **Begin Drawing**.
2. Connect the **Painter** output to the Target on both **Draw Line** and **End Drawing**. Set the Start and End points and the Pen. Shapes are recorded without changing any source pixels.
3. Connect the Image from **End Drawing** to the Target on **Save Image**. Use a separate output path ending in `.png` or `.jpg`. The result is the same Image with the recorded marks applied once. Other references to that Image see the new pixels. Call **Duplicate Image** before drawing to keep an independent original. The duplicate shares immutable pixel storage until one image changes.
4. Route **Failed** on load and save to an error handler and inspect **Error**. The same outputs are available on **Decode Image**, **Encode Image** and **Image From Pixels**.

**Begin Drawing** returns an **ImagePainter**. It accepts all **Painter** commands and is the only target for **End Drawing**. You can read the original pixels from another node until the session ends. To preview pending marks, call **Snapshot** with Size `0, 0` to use the image dimensions.

**End Drawing** with at least one mark replaces the pixels with a straight-alpha RGBA8 frame of the same size. Ending an empty session leaves the image unchanged. Shape keys belong to the session. Once the marks are part of the pixels, a new session cannot move or remove them by key. A finished painter cannot be used again. If two sessions overlap on the same Image, an attempt to commit stale changes reports an error.

In a form, use the Canvas itself as the **Painter** target. A group of rapid updates produces a single pending refresh. The view preserves shape keys across events. [Signal Board](../../FlowGUI/examples/SignalBoard.flowui) demonstrates moving a keyed marker and updating an Image View from a snapshot.

## Transform a group of shapes

Use **Set Transform** on the Painter before drawing. Scale is applied first, followed by clockwise Rotation in degrees and then Translation. The advanced **Pivot** point is the local center for scaling and rotation. With **Combine** enabled the new transform acts inside the current coordinate system. Otherwise it replaces the previous transform.

For example, set Translation to (120, 80), Rotation to 30 and Scale to (2, 1). Draw a rectangle centered on (0, 0), then use **Reset Transform** before drawing its caption at (120, 80). Only the rectangle rotates. Each command remembers its transform, including on a persistent Canvas. Drawing again with the same Key replaces the shape and its transform in place. A zero scale on either axis hides the shape.

Use **Draw Path** for open lines and closed polygons. Enable **Closed** to connect the ends and select the optional **Brush** under Advanced for a fill. Existing Draw Polyline and Draw Polygon graphs remain executable in 0.9.

## Choose the right input

| Data | Node | Meaning |
| --- | --- | --- |
| Path | Load Image | Read a PNG, JPEG or SVG file. |
| Encoded file bytes | Decode Image | Decode a complete PNG, JPEG or SVG. SVG becomes a raster at its intrinsic size. |
| Raw rows | Image From Pixels | Specify width, height, format and byte stride. Zero stride selects tight rows. Negative stride means the first logical row is at the end. |
| Blank surface | Create Image | Specify width, height and an optional background color. |
| Painter | Snapshot | Rasterize the current scene at the specified size, without ending the paint session. |

Use **Get Pixels** for packed, top-down rows in the requested format, **Convert Pixel Format** for another Image, or **Encode Image** for PNG or JPEG file bytes. JPEG uses a white background for transparency and accepts quality from 1 to 100. The codecs accept up to 256 MiB of input and the renderer supports up to 65,535 pixels per side and 67,108,864 pixels total. Image View has its own [display limits](../../FlowGUI/README.md#share-an-image-between-logic-plugins-and-forms).

## Recording shapes

**Make Point** produces a shared **Point2D**. Pass an array of points to **Draw Path** or a chart. Use **Make Color** for RGBA components from 0 to 255. Resolve theme colors in the form with **Theme Color** before drawing.

A Painter stores shapes in paint order. Empty keys append. A named key updates the shape at its existing position, including a complete polyline or polygon. **Remove Shape** deletes a keyed item. **Clear** removes the recorded marks and keeps the background. **Draw Ellipse** takes a bounding rectangle. For a circle, use equal radii with **Make Rect From Center**. **Draw Rectangle** supports rounded corners via Radius. **Draw Image** uses the source dimensions for zero destination dimensions.

### Arcs and sectors

Expand **Advanced** on **Draw Ellipse**. The start angle is measured in degrees from the rightmost point. Positive sweeps go clockwise in screen coordinates. The default sweep of 360 draws the whole ellipse. A sweep of zero clears a named mark. To draw a sector, set a smaller sweep. Turn on **Open Arc** for the curved edge alone. An arc without a pen width uses a two-pixel stroke in the brush color.

Search for **Draw Arc** or **Draw Pie** to insert the same node with a 90-degree sweep. **Key** on the drawing commands, **Radius** on rectangles and **Quality** on image encoding and saving are also under **Advanced**.

### Drawing text

**Draw Text** takes a Painter, Text, Position (the top left of the line box), Font and Color. Newlines start a new line. Reuse a Key to replace a caption, or pass an empty string to clear it.

Use **Make Font**, **Split Pin** or the **T** button beside a Font input. Size zero uses 16 pixels in drawings and the theme size on controls. Bold, Italic, Underline and Strikeout can be combined. For an exact typeface set **Font File** to a TTF or OTF file available at runtime. **Face** is the zero-based index in a collection. Leave Bold and Italic off if the file already contains those styles. The default for image export is Vazirmatn with the GLWidgets submodule or a system font otherwise.

Canvas keeps the text and shapes it at display time. Zooming uses the GLWidgets glyph atlas. **Snapshot** and **End Drawing** render the glyph outlines into pixels using HarfBuzz, SheenBidi and ThorVG. SVG export writes outlines so the viewer does not need the font. For consistent results across targets choose a file covering every character in the text.

### Edit values in FlowStudio

| Pin | Example | Components |
| --- | --- | --- |
| Point2D | `10, 20` | X, Y |
| Size2D | `320, 240` | Width, Height |
| Rect2D | `10, 20, 320, 240` | Position, Size |
| Pen | `#EE4422, 3` | Color, Width in pixels. Zero disables the outline on a filled shape. |
| Brush | `#2288FF80` | Fill color. Use `#00000000` for transparency. |

Edit these values inline or click the color swatch on a Color, Pen or Brush. Right-click an unconnected value pin and choose **Split Pin** to wire the components individually. Disconnect the component wires and choose **Recombine Pin** to restore the single pin. The chart examples use split Point inputs. **Export SVG** returns vector markup with embedded PNGs for raster shapes. Save it with a text writer.

## Plugin interoperability

Include `<FlowGraph/SharedTypes/Geometry.hpp>`, `<FlowGraph/SharedTypes/Image.hpp>` or `<FlowGraph/SharedTypes/Drawing.hpp>` and link FlowGraphCore. Core registers the shared types once. Do not register them again in a plugin. The current contract uses immutable sRGB CPU pixel buffers with one packed plane. Channel order is explicit in memory. An Image owns its backing Bytes and supports padded and bottom-up rows. Copy borrowed data before its owner can reuse it.

```cpp
auto image = fg::Image::create(width, height, fg::PixelFormat::BGR8,
                               {fg::Bytes(data, byteCount), 0, rowStride});
auto row = image->row(0); // read-only, valid while the Image is alive
```

Use a `std::shared_ptr<fg::Image>` parameter or return type to exchange an image across nodes. Take `image->snapshot()` before asynchronous use. A subsequent commit replaces the entire buffer and invalidates borrowed row spans on the live object. For a method on an existing type, use `reg.addExtension` as in [ImageProbe](../../Tests/ImageProbe.cpp). The plugin name qualifies the method ID. A const target is read-only. Rebuild plugins against the current FlowGraph SDK when the plugin ABI changes.

The plugin uses [ThorVG](https://github.com/thorvg/thorvg) for rasterization and [stb](https://github.com/nothings/stb) for PNG/JPEG codecs. CMake verifies pinned sources. With Studio enabled, the renderer is shared at build time with GLWidgets. Set `FG_BUILD_PLUGINS=OFF` to build without the standard plugins.

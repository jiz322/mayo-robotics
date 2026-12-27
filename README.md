# Mayo Robotics

**A lightweight desktop viewer for AI-assisted CAD and robotics.**

When an AI agent changes a CAD script, you still need to see what it built. Did the bracket move to the correct side? Does the knee bend around the right axis? Open the exported STEP or URDF, check the result, then go back to your editor with a precise correction.

Mayo Robotics is a community fork of [Mayo](https://github.com/fougue/mayo) by Fougue. It runs locally with no AI account, API key, or full CAD authoring suite required. Bring your own design tools and AI agent.

[Windows download](https://github.com/jiz322/mayo-robotics/releases/download/v0.10.0-robot.5/Mayo-Robotics-0.10.0-robot.5-win64.zip) · [STEP motion demo](https://github.com/jiz322/mayo-robotics/releases/download/v0.10.0-robot.5/STEP-Motion-Demo.zip) · [Sample robot](https://github.com/jiz322/mayo-robotics/releases/download/v0.10.0-robot.5/Big-Thigh-V9G.zip) · [Build from source](doc/robotics-build.md)

![Big Thigh V9G in Mayo Robotics with one knee bent and six joint controls visible](doc/big-thigh-v9g.png)

## Try it on Windows

The Windows download contains the viewer executable and uses the libraries from Mayo 0.10.0.

1. Download and extract [Mayo 0.10.0 for Windows x64](https://github.com/fougue/mayo/releases/download/v0.10.0/Mayo-0.10.0-win64-binaries.zip) into a new folder.
2. Extract the [Mayo Robotics ZIP](https://github.com/jiz322/mayo-robotics/releases/download/v0.10.0-robot.5/Mayo-Robotics-0.10.0-robot.5-win64.zip). Copy `mayo-robotics.exe` into the folder beside `mayo.exe`. Keep the DLLs and plugin directories in place.
3. Launch **mayo-robotics.exe**. The two viewers keep separate preferences and recent files.
4. Extract the [Big Thigh V9G sample](https://github.com/jiz322/mayo-robotics/releases/download/v0.10.0-robot.5/Big-Thigh-V9G.zip) and open `robot.urdf` with **File → Open**. Keep `assets/` beside it.

## Review an AI-generated design

**STEP assemblies.** Hover over a cover and press **Tab** to see behind it. Select the mounting hardware and press **I** to isolate it. Use Mayo’s measurement tools to check dimensions before asking your agent to revise the design.

**Move a STEP assembly.** Place `arm.joints.json` or `arm.urdf` beside `arm.step` and open the STEP file. Drag a link or use the joint sliders to pose the original solids. The [indexing arm demo](examples/step-motion) includes both formats.

**Define motion with an AI agent.** Choose **Motion → Export assembly structure**. Give the resulting component IDs, placements, bounds and cylinder axes to your agent with the [joint schema](doc/step-joints.schema.json). Load the JSON it writes and check each joint before relying on the result. [See the workflow and sample prompt](doc/step-motion.md).

**URDF robots.** Drag a link to move its nearest driving joint. Child links follow, and joint limits keep the pose in range. For precise values, type an angle in degrees or a distance in millimeters in the **Joints** panel.

**Try the pictured pose.** In [Big Thigh V9G](examples/big_thigh), set `hip_roll1` to **18°**, `hip_pitch1` to **47°**, and `knee1` to **−84°**. The other leg should stay still. Press **Reset pose** to start again. The [inspection arm](examples/inspection-arm.urdf) is a single-file example with an extending arm and a coupled gripper.

## Controls

The viewport starts in **SOLIDWORKS** mode. Use the toolbar menu to choose a different navigation style or reverse wheel zoom.

**Hide and restore.** Point at a part and tap **Tab**. It flashes in the selection color for 0.2 seconds as it disappears. Press **Shift + Tab** to bring it back with the same flash. You can tap Tab again immediately to reach the next part behind it. Your selection stays intact.

**Orbit sensitivity** controls how fast the view rotates when you hold the mouse wheel and drag. Find it in the **SOLIDWORKS** menu or the **Joints** panel. **Drag sensitivity** in the same panel controls how far a joint moves when you drag a link. The two settings are saved independently. Each ranges from 10% to 300% and starts at 100%.

After zooming at the pointer or panning, the view still rotates about the center of the visible model in its current pose. Middle-click a point on the model to pin a different center. Middle-click empty space to release the pin without changing the zoom, or press **F** to fit the model and release the pin.

| Input | Action |
| --- | --- |
| Left click / Ctrl + click | Select a component / toggle selection |
| Left drag on a link | Move its joint |
| Right drag on a rotating link | Rotate around its joint axis |
| Hold Shift during a joint drag | Move at one-tenth of the selected speed |
| Right click | Show component, pose, and view commands |
| Middle drag | Orbit around the visible model or the pinned point |
| Ctrl + middle drag | Pan |
| Shift + middle drag / wheel | Zoom / zoom at the pointer |
| Middle double-click / F | Fit visible geometry |
| Ctrl + 1 / 2 / 3 / 4 / 5 / 6 | Front / back / left / right / top / bottom, matching Mayo’s view cube |
| Ctrl + 7 | Isometric |
| Ctrl + 8 | Look normal to a clicked surface, then flip on repeat. With no usable selection, snap to the nearest principal axis |
| Space | Open the view menu |
| Z / Shift + Z | Zoom out / in |
| Arrow / Shift + arrow | Rotate 15° / 90° |
| Ctrl + arrow | Pan |
| Alt + left / right | Roll the view |
| Ctrl + Tab | Cycle documents in the same window |
| M / ruler icon | Open or close Measure |
| Esc in Measure | Clear the current measurement, then close the panel on a second press |
| Tab / Shift + Tab | Hide / restore a component under the pointer |
| Ctrl + Shift + Tab / I | Show all / isolate selection |
| Esc during a joint drag | Cancel the move |

## Measure in the current pose

Press **M** or click the ruler. The measure panel takes the place of the joint controls while you inspect a pose. Orbit and zoom still work. **Done** restores the joint panel and leaves the pose unchanged.

![Measuring a 30 mm center distance between two 12 mm holes](doc/measure.png)

1. Hover to preview a feature. Click once for dimensions such as edge length, circle diameter, face area or vertex coordinates. Automatic selection snaps to nearby vertices and edges. Use **Faces only**, **Edges only** or **Vertices only** for closely spaced features.
2. Click a second feature without holding Ctrl. The panel shows the minimum distance, signed model-space offsets from A to B, and the smaller angle for supported lines, axes and planes. The highlighted features and dimension stay on the model as you rotate it.
3. For two circular rims, select **Center to center** to measure hole spacing. **Axis to axis** gives the shortest distance between the infinite axes of round features. **Point to point** measures the two clicked positions instead of finding the closest features. Mesh points are sampled from the displayed geometry.
4. Select units and decimal places, then **Copy results** for tab-separated values. Click again to start a new pair or click empty space to clear. **Classic measurement tools** opens the original Mayo panel for other operations, including bounding boxes.

Text, controls, picking and measurement labels follow each monitor’s Windows display scale, including fractional settings like 150% and 225%.

## What the viewer models

- URDF provides the link tree, joint origins, axes, and limits. The viewer supports revolute, continuous, prismatic, fixed, and mimic joints. Expand Xacro before opening a model.
- Posing uses forward kinematics. Motion is a temporary preview. Reopening resets the pose. The new Measure panel uses visible part placements, while geometry exports may refer to the original positions.
- STEP assemblies without a matching joint file remain static. The viewer does not infer mates, solve inverse kinematics, or check collisions. Use a simulator or engineering analysis tool when those checks matter.

## Development

[Build and test instructions](doc/robotics-build.md) cover the dependencies, CMake options, and offscreen integration tests. For an issue, include the viewer version, operating system, steps to reproduce, and a small model you can share. Contributions that improve CAD inspection and robot interaction are welcome.

The `main` branch contains this fork. The `develop` branch tracks upstream Mayo. This edition starts from [Mayo 0.10.0](https://github.com/fougue/mayo/tree/14010404bba680384e071f32f81e4fa1b20654cf) and uses Qt and Open CASCADE.

## License

Mayo Robotics retains Mayo’s [BSD 2-Clause license](LICENSE.txt). See [third-party notices](doc/3rdparty_licenses.md) and the [sample credits](examples/README.md). This community project is independent of Fougue and Dassault Systèmes.

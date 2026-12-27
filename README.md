# Mayo Robotics

**A lightweight desktop viewer for AI-assisted CAD and robotics.**

When an AI agent changes a CAD script, you still need to see what it built. Did the bracket move to the correct side? Does the knee bend around the right axis? Open the exported STEP or URDF, check the result, then go back to your editor with a precise correction.

Mayo Robotics is a community fork of [Mayo](https://github.com/fougue/mayo) by Fougue. It runs locally with no AI account, API key, or full CAD authoring suite required. Bring your own design tools and AI agent.

[Windows download](https://github.com/jiz322/mayo-robotics/releases/download/v0.10.0-robot.4/Mayo-Robotics-0.10.0-robot.4-win64.zip) · [STEP motion demo](https://github.com/jiz322/mayo-robotics/releases/download/v0.10.0-robot.4/STEP-Motion-Demo.zip) · [Sample robot](https://github.com/jiz322/mayo-robotics/releases/download/v0.10.0-robot.4/Big-Thigh-V9G.zip) · [Build from source](doc/robotics-build.md)

![Big Thigh V9G in Mayo Robotics with one knee bent and six joint controls visible](doc/big-thigh-v9g.png)

## Try it on Windows

The Windows download contains the viewer executable and uses the libraries from Mayo 0.10.0.

1. Download and extract [Mayo 0.10.0 for Windows x64](https://github.com/fougue/mayo/releases/download/v0.10.0/Mayo-0.10.0-win64-binaries.zip) into a new folder.
2. Extract the [Mayo Robotics ZIP](https://github.com/jiz322/mayo-robotics/releases/download/v0.10.0-robot.4/Mayo-Robotics-0.10.0-robot.4-win64.zip). Copy `mayo-robotics.exe` into the folder beside `mayo.exe`. Keep the DLLs and plugin directories in place.
3. Launch **mayo-robotics.exe**. The two viewers keep separate preferences and recent files.
4. Extract the [Big Thigh V9G sample](https://github.com/jiz322/mayo-robotics/releases/download/v0.10.0-robot.4/Big-Thigh-V9G.zip) and open `robot.urdf` with **File → Open**. Keep `assets/` beside it.

## Review an AI-generated design

**STEP assemblies.** Hover over a cover and press **Tab** to see behind it. Select the mounting hardware and press **I** to isolate it. Use Mayo’s measurement tools to check dimensions before asking your agent to revise the design.

**Move a STEP assembly.** Place `arm.joints.json` or `arm.urdf` beside `arm.step` and open the STEP file. Drag a link or use the joint sliders to pose the original solids. The [indexing arm demo](examples/step-motion) includes both formats.

**Define motion with an AI agent.** Choose **Motion → Export assembly structure**. Give the resulting component IDs, placements, bounds and cylinder axes to your agent with the [joint schema](doc/step-joints.schema.json). Load the JSON it writes and check each joint before relying on the result. [See the workflow and sample prompt](doc/step-motion.md).

**URDF robots.** Drag a link to move its nearest driving joint. Child links follow, and joint limits keep the pose in range. For precise values, type an angle in degrees or a distance in millimeters in the **Joints** panel.

**Try the pictured pose.** In [Big Thigh V9G](examples/big_thigh), set `hip_roll1` to **18°**, `hip_pitch1` to **47°**, and `knee1` to **−84°**. The other leg should stay still. Press **Reset pose** to start again. The [inspection arm](examples/inspection-arm.urdf) is a single-file example with an extending arm and a coupled gripper.

## Controls

The viewport starts in **SOLIDWORKS** mode. Use the toolbar menu to choose a different navigation style or reverse wheel zoom.

| Input | Action |
| --- | --- |
| Left click / Ctrl + click | Select a component / toggle selection |
| Left drag on a link | Move its joint |
| Right drag on a rotating link | Rotate around its joint axis |
| Right click | Show component, pose, and view commands |
| Middle drag | Orbit |
| Ctrl + middle drag | Pan |
| Shift + middle drag / wheel | Zoom / zoom at the pointer |
| Middle double-click / F | Fit visible geometry |
| Tab / Shift + Tab | Hide / restore a component under the pointer |
| Ctrl + Shift + Tab / I | Show all / isolate selection |
| Esc during a joint drag | Cancel the move |

## What the viewer models

- URDF provides the link tree, joint origins, axes, and limits. The viewer supports revolute, continuous, prismatic, fixed, and mimic joints. Expand Xacro before opening a model.
- Posing uses forward kinematics. Motion is a temporary preview. Reopening resets the pose, and geometry exports or measurements may refer to the original positions.
- STEP assemblies without a matching joint file remain static. The viewer does not infer mates, solve inverse kinematics, or check collisions. Use a simulator or engineering analysis tool when those checks matter.

## Development

[Build and test instructions](doc/robotics-build.md) cover the dependencies, CMake options, and offscreen integration tests. For an issue, include the viewer version, operating system, steps to reproduce, and a small model you can share. Contributions that improve CAD inspection and robot interaction are welcome.

The `main` branch contains this fork. The `develop` branch tracks upstream Mayo. This edition starts from [Mayo 0.10.0](https://github.com/fougue/mayo/tree/14010404bba680384e071f32f81e4fa1b20654cf) and uses Qt and Open CASCADE.

## License

Mayo Robotics retains Mayo’s [BSD 2-Clause license](LICENSE.txt). See [third-party notices](doc/3rdparty_licenses.md) and the [sample credits](examples/README.md). This community project is independent of Fougue and Dassault Systèmes.

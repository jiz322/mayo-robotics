# Build and test Mayo Robotics

Use the `main` branch of [jiz322/mayo-robotics](https://github.com/jiz322/mayo-robotics). The upstream `develop` branch does not contain the fork's robotics features.

## Dependencies

The tested Windows x64 build uses MSVC 2022, C++17, CMake, Ninja, Qt 5.15, Open CASCADE 7.9.3, and Assimp 6.0.5. Use matching architectures and runtime libraries. See Mayo’s upstream setup guides for [Windows](https://github.com/fougue/mayo/wiki/Build-instructions-for-Windows), [Linux](https://github.com/fougue/mayo/wiki/Build-instructions-for-Linux) and [macOS](https://github.com/fougue/mayo/wiki/Build-instructions-for-macOS). The robotics changes have been tested on Windows x64.

Assimp enables mesh-backed robots such as Big Thigh. Without it you can use the primitive-only inspection arm. The URDF reader belongs to the graphical viewer. The upstream `mayo-conv` CLI does not implement this interactive workflow.

## Configure and build

Start in a compiler environment with CMake and Ninja on PATH. Make the Qt, Open CASCADE and Assimp development packages visible to CMake using `CMAKE_PREFIX_PATH` or their package directories (`Qt5_DIR`, `OpenCASCADE_DIR`, `assimp_DIR`). Reconfigure existing builds so CMake picks up the new viewer sources.

```sh
git clone --branch main https://github.com/jiz322/mayo-robotics.git
cd mayo-robotics
cmake -S . -B build-robotics -G Ninja -DCMAKE_BUILD_TYPE=Release -DMayo_BuildPluginAssimp=ON -DMayo_BuildConvCli=OFF
cmake --build build-robotics --target mayo --parallel
```

The executable is `build-robotics/mayo` or `build-robotics/mayo.exe`. Make the matching runtime libraries and Qt platform plugins available before launching. If your Windows SDK layout supports Mayo’s deployment step, configure with `-DMayo_PostBuildCopyRuntimeDLLs=ON`. The binary in the Windows release is renamed `mayo-robotics.exe` so it can live alongside the upstream executable.

## Package the Windows x64 download

Use a trusted x64 Release build with the dependency versions above and `Mayo_RoboticsViewTests=OFF`. From the repository root on Windows, run the [packaging script](../scripts/package-windows.py) with Python 3.9 or later. Python is only needed to build the ZIP.

```powershell
python scripts/package-windows.py --viewer build-robotics/mayo.exe
```

For a multi-configuration build, pass `--viewer build-robotics/Release/mayo.exe`. To package offline, add `--runtime path/to/Mayo-0.10.0-win64-binaries.zip`. Otherwise the script downloads that ZIP from Fougue's release. It verifies the SHA-256 digest before using the runtime, excludes the upstream executables, and adds the viewer, examples and notices. It extracts the result and runs `mayo-robotics.exe --version` with only Windows System32 on `PATH`.

Upload `build-windows-package/Mayo-Robotics-Windows-x64.zip` and its `.zip.sha256` file to the matching release. Before publishing, launch the extracted viewer and open the STEP and URDF examples in `examples/`. Check the runtime pin, version check and [library notices](windows-runtime/Sources.txt) when changing dependencies.

## Viewer integration tests

For a local test build, run the following from the repository root. Use a desktop session with a working OpenGL driver. Qt creates a hidden window and dispatches input events to the real 3D view. Run the same release configuration with the same dependencies and make its DLLs and plugins available before running CTest.

```sh
cmake -S . -B build-check -G Ninja -DCMAKE_BUILD_TYPE=Release -DMayo_BuildPluginAssimp=ON -DMayo_BuildConvCli=OFF -DMayo_RoboticsViewTests=ON
cmake --build build-check --target mayo --parallel
ctest --test-dir build-check -C Release -R robotics --output-on-failure
```

With CMake older than 3.20, run the last command from `build-check` without `--test-dir build-check`.

| Test | What it checks |
| --- | --- |
| `robotics.visibility` | Visibility, selection, isolation, face normals, measurements, shared numbering across tools and documents, comment edits, multi-stroke drawing, undo, cancel and paired PNG/TXT export at 100% |
| `robotics.measure_4k` | The same checks at 225%, including annotation placement, hole rim and axis spacing, point distances, angles, unit conversion, and restoring classic tools |
| `robotics.arm` | Primitive geometry, continuous rotation, prismatic motion, mimic and fixed joints |
| `robotics.step_json` | Mixed annotations on the indexing arm, native STEP geometry, JSON priority, occurrence IDs, rotated linear travel, invalid definitions, export, detach and reload |
| `robotics.step_urdf` | The same assembly using a URDF companion and the .stp extension at 1.5 display scaling |
| `robotics.big_thigh` | All 55 visual instances, six controls, parent-child motion, limits, drags, orbit, zoom and reset |
| `robotics.big_thigh_hidpi` | The same V9G checks at a Qt display scale of 1.5 |

Each test gets its own directory under `build-check/robotics-tests` with isolated settings and results. The robot tests also capture the initial and posed views. The two Big Thigh tests require Assimp. The test harness is excluded from the default build.

## Import details

Open one expanded URDF per document. Relative mesh paths resolve from the URDF directory. The reader also accepts local absolute paths, `file://` URIs and common local `package://` layouts. It searches nearby package roots and the directories supplied through `ROS_PACKAGE_PATH`, `AMENT_PREFIX_PATH` and `CMAKE_PREFIX_PATH`.

Visual geometry can be a box, cylinder, sphere, STL, OBJ, DAE, PLY or GLB. A link without visual elements falls back to collision geometry. URDF colors and scale are supported. Use **Import notes** to identify missing geometry, locked joints and unsupported joint types. Floating and planar joints stay at their origins.

The reader converts meters to millimeters and keeps angles in radians internally. The joints panel displays millimeters and degrees. A link’s world transform is its parent’s transform followed by the URDF joint origin and its axis motion. The visual origin is applied last. Pose changes update scene objects without rewriting the CAD document or the input files.

## Source map

- [STEP assembly export and motion definitions](../src/app/step_motion.cpp)
- [URDF reader and joint transforms](../src/app/urdf_robot.cpp)
- [Joints panel and mouse controls](../src/app/robot_controls.cpp)
- [Measurement panel, picking and dimensions](../src/app/quick_measure.cpp)
- [Numbered shapes, drawings, comments and image overlays](../src/app/issue_arrows.cpp)
- [Paired feedback files, project folders and isolated part names](../src/app/issue_screenshot.cpp)
- [Visibility shortcuts](../src/app/widget_gui_document.cpp)
- [Graphics picking and visibility](../src/gui/gui_document.cpp)
- [Integration tests](../tests/robotics)

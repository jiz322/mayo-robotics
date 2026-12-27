# Move a STEP assembly

Mayo Robotics reads an assembly from STEP and its motion from a small companion file. The solids keep their STEP shapes and colors. You can change a pivot, axis, or limit without regenerating the geometry.

## Try the indexing arm

Extract the [STEP motion demo](https://github.com/jiz322/mayo-robotics/releases/download/v0.10.0-robot.4/STEP-Motion-Demo.zip) or open [indexer.step](../examples/step-motion/indexer.step) in a checkout. Keep the three files together.

1. Open **indexer.step**. The Joints panel shows `indexer.joints.json` as the active file.
2. Left-drag the orange housing to swing the arm. Drag the silver shaft to extend it. In the panel, enter **38°** for swing and **24 mm** for extend. Press **F** over the viewport to fit the result.
3. Choose **Motion → Load joint definitions** and select [indexer.urdf](../examples/step-motion/indexer.urdf). The same two controls now come from a URDF with no visual meshes.
4. Choose **Motion → Return to static assembly** to restore the original STEP placements. You can use **Motion → Reload joint definitions** to reconnect the automatic file.

![The indexing arm swung 38 degrees and extended 24 millimeters](step-indexer.png)

## File discovery

For `arm.step` or `arm.stp`, Mayo Robotics looks in the same folder for `arm.joints.json` first and `arm.urdf` second. A nearby `robot.urdf` is a fallback when all top-level groups match and at least two groups exist. Without a match the STEP opens as a static assembly.

**Motion → Load joint definitions** selects a local URDF or JSON explicitly. **Reload joint definitions** rereads the current file after an edit, or tries automatic discovery again when static. A successful load restores the initial pose. If a selected file is invalid, the last working pose stays in place. Hover over **Motion !** for the error. Fix a broken same-name file before expecting automatic discovery to use a lower-priority file.

## Give an AI agent the assembly structure

1. Open the STEP file and choose **Motion → Export assembly structure**. Save the proposed `arm.assembly.json`.
2. Give your coding agent the exported structure, the [JSON schema](step-joints.schema.json), and your design intent. Include the CAD-generating script if available. Use an instruction like this.

> Read arm.assembly.json and the STEP joints schema. The base is stationary. The arm turns about the pin through its hub with a range of −135° to 135°. The shaft slides along the arm by 0 to 35 mm. Write arm.joints.json using STEP world coordinates at rest. Use occurrence IDs when names repeat. Tell me which axes and component relationships you inferred and flag any ambiguity.

3. Load `arm.joints.json` from **Motion**. Move one joint at a time and verify the pivot, direction, descendants and limits. Edit the JSON and reload it to iterate.

The export uses millimeters. Each occurrence has an ID, name, kind, optional parent, and the world placement as a row-major 3×4 matrix. Bounds contain the minimum and maximum corners in assembly coordinates. When available, the export includes up to 16 distinct cylindrical surfaces per part. Each cylinder lists the axis direction, the point on its axis closest to the assembly origin, and its radius. These are geometric clues. A cylindrical hole alone does not establish a bearing, a moving shaft, or its allowable travel. The export always describes the original unposed STEP geometry.

## Joint JSON v1

The [complete demo](../examples/step-motion/indexer.joints.json) uses two joints.

```json
{
  "version": 1,
  "name": "Indexing arm",
  "joints": [
    {
      "name": "swing",
      "type": "revolute",
      "parent": "Base",
      "child": "Arm",
      "origin_mm": [20, -8, 0],
      "axis": [0, 0, 1],
      "limits_deg": [-135, 135]
    },
    {
      "name": "extend",
      "type": "prismatic",
      "parent": "Arm",
      "child": "Slider",
      "axis": [1, 0, 0],
      "limits_mm": [0, 35]
    }
  ]
}
```

- Define one rooted tree. Each child has one parent. Use unique joint names. Joint order does not matter. Use `$world` for a stationary virtual root.
- Specify `origin_mm` and `axis` in the **assembled STEP coordinate system at rest**. An axis moves with its parent. Translation is in millimeters. Rotation follows the right-hand rule. This differs from the local joint frames used in URDF.
- A `revolute` joint needs an origin, axis and `limits_deg`. A `continuous` joint needs an origin and axis. A `prismatic` joint needs an axis and `limits_mm`. A `fixed` joint attaches its child rigidly. Bounded ranges must increase and include zero.
- Name a STEP group or a part directly. The closest explicitly bound ancestor controls a part. A same-named group takes precedence over its own descendants. If two separate components share a name, use their exported occurrence IDs.
- An optional `bindings` object maps each logical link to a component name or ID, an array of components that move together, or an empty array for a virtual frame. For example, `"bindings": {"Arm": "@1/2", "Slider": ["@1/3/1", "@1/3/2"]}`. Include every part that should follow that link. IDs depend on assembly order. Re-export them after changing the structure.

## Reusing an existing URDF

Match link names to STEP groups or parts and align the STEP rest pose with the URDF base frame. Only the link and joint definitions are needed. A companion URDF does not load mesh files. Standard URDF distances use meters and joint angles use radians. The viewer converts to millimeters and degrees for the controls. A fixed frame with no geometry can be absent from STEP.

STEP motion is a visual preview. Reset or detach before measuring or exporting source geometry. The viewer does not solve mates, closed loops, inverse kinematics, or collisions. Changing the pose never writes back to the STEP or companion file.

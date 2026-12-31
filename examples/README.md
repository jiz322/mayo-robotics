# Motion examples

## STEP indexing arm

Open [indexer.step](step-motion/indexer.step) with its JSON and URDF companions in the same folder. The [STEP guide](../doc/step-motion.md) shows how to pose the arm, switch definitions, and export an assembly for an AI agent.

## Big Thigh V9G

[Open robot.urdf](big_thigh/robot.urdf) from a checkout or extract the [whole sample ZIP](https://github.com/jiz322/mayo-robotics/releases/download/v0.10.0-robot.7/Big-Thigh-V9G.zip). The file references local meshes. Keep the `assets` folder in the same directory as `robot.urdf`.

Big Thigh is a two-legged robot contributed by [jiz322](https://github.com/jiz322). This V9G export contains eight links, six independently adjustable joints, and a fixed IMU frame. Its visual and collision elements reference 67 distinct STL files. Mayo Robotics renders the 55 visual elements.

To see the difference between a joint rotation and a camera rotation, left-drag a shin. Only the knee and the attached parts should move. Now hold down the middle button and drag to orbit the whole assembly. Try the following angles to reproduce the [README image](../doc/big-thigh-v9g.png).

| Joint | First leg | Second leg |
| --- | ---: | ---: |
| Hip roll | 18° | 0° |
| Hip pitch | 47° | 0° |
| Knee | −84° | 0° |

The viewer reads the sign and travel limits from each joint. Select **Reset pose** to return both legs to their starting position.

## Inspection arm

[inspection-arm.urdf](inspection-arm.urdf) needs no mesh files. Try turning the base through 370°, setting the elbow to −20°, extending the arm by 82.5 mm, and setting the grip to 20 mm. The second finger follows the first through a mimic joint.

## License

The STEP demo, robot descriptions and Big Thigh sample meshes are included under the project’s [BSD 2-Clause license](../LICENSE.txt).

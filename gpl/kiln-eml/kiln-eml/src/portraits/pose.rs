// SPDX-License-Identifier: GPL-3.0-or-later
//! Kiln: a creature posed for its portrait. Pure functions over the game's records (as EML's reader maps them to
//! JSON) and render data; nothing here reads files. Used by the `"style": "pack"` drawing only.
//!
//! What the game stores, as checked on data build 1287369:
//!
//! - A `keen::RenderModel` names its skeleton (`hierarchy`, a `keen::ModelHierarchyResource`), the joints its vertices
//!   use (`skinningMap`: the model's joint i is the hierarchy's joint skinningMap[i]) and per vertex, in
//!   `skinningData` of its render data, 8 bytes: four joint numbers (into skinningMap) then their four weights
//!   (u8, summing to 255). Mesh m's vertex v is entry `skinVertexOffset + v`.
//! - The hierarchy has the joints' parents (65535: none), their local default pose (`defaultPoseJoints`: orientation
//!   x y z w, position, scale) and `skinToJointMatrices` (the default pose's inverse; `rot`'s x, y and z are its
//!   columns). The default pose is the bind pose: the mesh as stored (arms out for humanoids).
//! - A `keen::JointAnimation` is for the hierarchy whose `hierarchyHash` is FNV-1a 64 over its joint names (u32,
//!   little-endian). Its data (`data`, 16-byte blocks) is cut into segments (`headers`); each segment holds, for
//!   orientations, then positions, then scales: one u64 key mask per non-constant joint (a bit per frame of the
//!   segment), then per non-constant joint its number (u16) and one key per mask bit (orientation: x y z w then a
//!   tangent, 8 i16; position and scale: x y z then a tangent, 6 i16), then per constant joint its number and value
//!   (4 or 3 i16), then the count and numbers of the joints the animation leaves alone (u16), padded to 8 bytes from
//!   the segment's start. An orientation is i16 / 32767 (normalised), a position i16 * positionFactor, a scale
//!   i16 * scaleFactor. The first key of a segment is its first frame.
//! - The template's `keen::ecs::AnimationGraphResourceComponent2` names its animation graph; the runtime graph
//!   (`keen::anim_graph::runtime_graph::AnimationGraphResource2_0`, the same GUID) is a tree of nodes from
//!   `rootNode`. A state machine's states have debug names ("Idle", "Alive"); a clip node names a JointAnimation.
//!
//! The portrait uses the first frame of the idle animation (`idle_clip`): the state machines' idle states (else
//! their entry states), through layers (their base), selectors (their first input) and cached poses, to the first
//! clip that is not additive. Joints the animation leaves alone keep their default pose. A joint left alone that
//! sits far from its parent in the default pose (a weapon parked beside the body in the bind pose) and what hangs
//! from it are hidden (`detached_joints`), so nothing floats beside the creature.

use serde_json::Value;

use super::raster;

/// A rotation: x, y, z, w.
pub type Quat = [f32; 4];
/// An affine transform as three rows of four: the 3x3 linear part and the translation in the last column.
pub type Mat = [[f32; 4]; 3];

const IDENTITY: Mat = [[1.0, 0.0, 0.0, 0.0], [0.0, 1.0, 0.0, 0.0], [0.0, 0.0, 1.0, 0.0]];

/// One joint's local transform.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Joint {
    pub rotation: Quat,
    pub position: [f32; 3],
    pub scale: [f32; 3],
}

/// A `keen::ModelHierarchyResource`.
#[derive(Clone, Debug, PartialEq)]
pub struct Hierarchy {
    /// The joints' name hashes.
    pub names: Vec<u32>,
    pub parents: Vec<Option<usize>>,
    /// The local default (bind) pose.
    pub default_pose: Vec<Joint>,
    /// The bind pose's inverse per joint.
    pub skin_to_joint: Vec<Mat>,
}

/// The most joints a hierarchy or an animation may have.
pub const MAX_JOINTS: usize = 4096;

fn field<'a>(record: &'a Value, name: &str) -> Result<&'a Value, String> {
    match record.get(name) {
        Some(v) if !v.is_null() => Ok(v),
        _ => Err(format!("the record has no {name}")),
    }
}

fn list<'a>(record: &'a Value, name: &str) -> Result<&'a Vec<Value>, String> {
    field(record, name)?.as_array().ok_or_else(|| format!("{name} is not a list"))
}

fn num(v: &Value, name: &str) -> Result<f32, String> {
    let n = field(v, name)?.as_f64().ok_or_else(|| format!("{name} is not a number"))? as f32;
    if n.is_finite() { Ok(n) } else { Err(format!("{name} is not a finite number")) }
}

fn vec3(v: &Value, name: &str) -> Result<[f32; 3], String> {
    let v = field(v, name)?;
    Ok([num(v, "x")?, num(v, "y")?, num(v, "z")?])
}

fn quat(v: &Value, name: &str) -> Result<Quat, String> {
    let v = field(v, name)?;
    Ok(normalize4([num(v, "x")?, num(v, "y")?, num(v, "z")?, num(v, "w")?]))
}

fn normalize4(q: Quat) -> Quat {
    let l = (q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]).sqrt();
    if l > 0.0 && l.is_finite() { q.map(|c| c / l) } else { [0.0, 0.0, 0.0, 1.0] }
}

/// Reads a hierarchy record.
pub fn parse_hierarchy(record: &Value) -> Result<Hierarchy, String> {
    let names: Vec<u32> = list(record, "jointNames")?
        .iter()
        .map(|n| n.as_u64().and_then(|n| u32::try_from(n).ok()).ok_or("a joint name is not a u32"))
        .collect::<Result<_, _>>()?;
    let n = names.len();
    if n == 0 || n > MAX_JOINTS {
        return Err(format!("a hierarchy of {n} joints"));
    }
    let parents: Vec<Option<usize>> = list(record, "jointParentIndices")?
        .iter()
        .enumerate()
        .map(|(i, p)| match p.as_u64() {
            Some(65535) => Ok(None),
            // A parent comes before its child, so one pass from the root gives every joint's transform.
            Some(p) if (p as usize) < i => Ok(Some(p as usize)),
            _ => Err(format!("joint {i}'s parent {p} is not an earlier joint")),
        })
        .collect::<Result<_, _>>()?;
    let default_pose: Vec<Joint> = list(record, "defaultPoseJoints")?
        .iter()
        .map(|j| {
            Ok(Joint { rotation: quat(j, "orientation")?, position: vec3(j, "position")?, scale: vec3(j, "scale")? })
        })
        .collect::<Result<_, String>>()?;
    let skin_to_joint: Vec<Mat> = list(record, "skinToJointMatrices")?
        .iter()
        .map(|m| {
            let rot = field(m, "rot")?;
            let (x, y, z, t) = (vec3(rot, "x")?, vec3(rot, "y")?, vec3(rot, "z")?, vec3(m, "pos")?);
            Ok([0, 1, 2].map(|r| [x[r], y[r], z[r], t[r]]))
        })
        .collect::<Result<_, String>>()?;
    // The default pose is padded to a multiple of 4 joints (`defaultPose.alignedJointCount`).
    let mut default_pose = default_pose;
    if default_pose.len() >= n && default_pose.len() < n + 4 {
        default_pose.truncate(n);
    }
    if parents.len() != n || default_pose.len() != n || skin_to_joint.len() != n {
        return Err(format!(
            "the hierarchy's lists differ: {n} names, {} parents, {} default joints, {} skin matrices",
            parents.len(),
            default_pose.len(),
            skin_to_joint.len()
        ));
    }
    Ok(Hierarchy { names, parents, default_pose, skin_to_joint })
}

/// What a JointAnimation's `hierarchyHash` is: FNV-1a 64 over the joint names.
pub fn hierarchy_hash(names: &[u32]) -> u64 {
    let mut hash: u64 = 0xcbf2_9ce4_8422_2325;
    for b in names.iter().flat_map(|n| n.to_le_bytes()) {
        hash ^= b as u64;
        hash = hash.wrapping_mul(0x0100_0000_01b3);
    }
    hash
}

/// A segment's header.
#[derive(Clone, Copy, Debug, Default, PartialEq)]
struct Segment {
    offset: usize,
    /// Used and non-constant joints: orientation, position, scale.
    used: [usize; 3],
    varying: [usize; 3],
}

/// A `keen::JointAnimation`.
#[derive(Clone, Debug, PartialEq)]
pub struct Animation {
    pub hierarchy_hash: u64,
    pub joint_count: usize,
    pub position_factor: f32,
    pub scale_factor: f32,
    segments: Vec<Segment>,
    data: Vec<u8>,
}

/// The largest animation data read (the game's longest are about 2 MB).
pub const MAX_ANIMATION_BYTES: usize = 32 << 20;

fn count(v: &Value, name: &str) -> Result<usize, String> {
    field(v, name)?.as_u64().map(|n| n as usize).ok_or_else(|| format!("{name} is not a count"))
}

/// Reads an animation record.
pub fn parse_animation(record: &Value) -> Result<Animation, String> {
    let hierarchy_hash = field(record, "hierarchyHash")?.as_u64().ok_or("hierarchyHash is not a u64")?;
    let joint_count = count(record, "jointCount")?;
    if joint_count == 0 || joint_count > MAX_JOINTS {
        return Err(format!("an animation of {joint_count} joints"));
    }
    let segments: Vec<Segment> = list(record, "headers")?
        .iter()
        .map(|h| {
            let k = |name: &str| count(h, name);
            Ok(Segment {
                offset: k("dataOffset")?,
                used: [k("usedOrientationJoints")?, k("usedPositionJoints")?, k("usedScaleJoints")?],
                varying: [k("nonConstOrientationJoints")?, k("nonConstPositionJoints")?, k("nonConstScaleJoints")?],
            })
        })
        .collect::<Result<_, String>>()?;
    let blocks = list(record, "data")?;
    if blocks.len() * 16 > MAX_ANIMATION_BYTES {
        return Err(format!("{} bytes of animation data", blocks.len() * 16));
    }
    let mut data = Vec::with_capacity(blocks.len() * 16);
    for block in blocks {
        let bytes = list(block, "data")?;
        if bytes.len() != 16 {
            return Err("an animation data block is not 16 bytes".into());
        }
        for b in bytes {
            data.push(b.as_u64().and_then(|b| u8::try_from(b).ok()).ok_or("an animation data byte is not a u8")?);
        }
    }
    Ok(Animation {
        hierarchy_hash,
        joint_count,
        position_factor: num(record, "positionFactor")?,
        scale_factor: num(record, "scaleFactor")?,
        segments,
        data,
    })
}

/// One frame of an animation: per joint of the animation's hierarchy, what it sets (None: left alone).
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Frame {
    pub rotation: Vec<Option<Quat>>,
    pub position: Vec<Option<[f32; 3]>>,
    pub scale: Vec<Option<[f32; 3]>>,
}

/// Reads a segment's bytes with bounds checks.
struct Reader<'a> {
    data: &'a [u8],
    at: usize,
}

impl Reader<'_> {
    fn take(&mut self, n: usize) -> Result<&[u8], String> {
        let end = self.at.checked_add(n).filter(|&e| e <= self.data.len()).ok_or("the animation data ends early")?;
        let bytes = &self.data[self.at..end];
        self.at = end;
        Ok(bytes)
    }

    fn u16(&mut self) -> Result<u16, String> {
        self.take(2).map(|b| u16::from_le_bytes([b[0], b[1]]))
    }

    fn u64(&mut self) -> Result<u64, String> {
        self.take(8).map(|b| u64::from_le_bytes(b.try_into().unwrap_or_default()))
    }

    fn i16s<const N: usize>(&mut self) -> Result<[f32; N], String> {
        let b = self.take(2 * N)?;
        Ok(std::array::from_fn(|i| i16::from_le_bytes([b[2 * i], b[2 * i + 1]]) as f32))
    }
}

/// The animation's first frame: the first key, or the constant value, of every joint it uses in its first segment.
pub fn first_frame(animation: &Animation) -> Result<Frame, String> {
    let segment = animation.segments.first().ok_or("the animation has no segments")?;
    let n = animation.joint_count;
    let mut frame = Frame { rotation: vec![None; n], position: vec![None; n], scale: vec![None; n] };
    let mut r = Reader { data: &animation.data, at: segment.offset };
    let start = segment.offset;
    for kind in 0..3 {
        let (used, varying) = (segment.used[kind], segment.varying[kind]);
        if varying > used || used > n {
            return Err(format!("a segment with {varying} varying of {used} used joints of {n}"));
        }
        let mut masks = Vec::with_capacity(varying);
        for _ in 0..varying {
            masks.push(r.u64()?);
        }
        let mut seen = vec![false; n];
        let mut set = |j: u16, frame: &mut Frame, value: &[f32]| -> Result<(), String> {
            let j = j as usize;
            if j >= n || seen[j] {
                return Err(format!("joint {j} is out of range or named twice"));
            }
            seen[j] = true;
            match kind {
                0 => {
                    let q = normalize4([value[0], value[1], value[2], value[3]].map(|c| c / 32767.0));
                    frame.rotation[j] = Some(q);
                }
                1 => frame.position[j] = Some([0, 1, 2].map(|k| value[k] * animation.position_factor)),
                _ => frame.scale[j] = Some([0, 1, 2].map(|k| value[k] * animation.scale_factor)),
            }
            Ok(())
        };
        for mask in masks {
            let j = r.u16()?;
            let keys = mask.count_ones() as usize;
            if keys == 0 {
                return Err(format!("joint {j} varies with no keys"));
            }
            let first = if kind == 0 { r.i16s::<8>()?.to_vec() } else { r.i16s::<6>()?.to_vec() };
            r.take((keys - 1) * if kind == 0 { 16 } else { 12 })?;
            set(j, &mut frame, &first)?;
        }
        for _ in varying..used {
            let j = r.u16()?;
            let value = if kind == 0 { r.i16s::<4>()?.to_vec() } else { r.i16s::<3>()?.to_vec() };
            set(j, &mut frame, &value)?;
        }
        let left = r.u16()? as usize;
        if left + used != n {
            return Err(format!("a segment leaves {left} joints alone and uses {used} of {n}"));
        }
        r.take(2 * left)?;
        r.at = start + (r.at - start).div_ceil(8) * 8;
    }
    Ok(frame)
}

/// The idle clip a graph plays first: the animation's GUID and the names of the states on the way.
#[derive(Clone, Debug, PartialEq)]
pub struct IdleClip {
    pub animation: String,
    pub states: Vec<String>,
}

/// State names that are not a creature standing at rest.
const NOT_IDLE: [&str; 8] = ["die", "death", "dead", "sleep", "underground", "burrow", "spawn", "hidden"];

/// The deepest path `idle_clip` follows from the root (in nodes). The game's own graphs need far fewer: data build
/// 1287369's whole creature pack is the same with this bound.
pub const MAX_GRAPH_DEPTH: usize = 256;

fn node_ref(v: Option<&Value>) -> Option<u64> {
    v?.get("value")?.as_u64()
}

/// The first frame's clip of a runtime animation graph (see the module's notes), or None.
pub fn idle_clip(graph: &Value) -> Option<IdleClip> {
    let mut nodes = std::collections::HashMap::new();
    let mut states: std::collections::HashMap<u64, Vec<&Value>> = std::collections::HashMap::new();
    for node in graph.get("nodeDefinitions")?.as_array()? {
        let kind = node.get("$type")?.as_str()?.rsplit("::").next()?.trim_end_matches("NodeDefinition");
        let value = node.get("$value")?;
        let Some(id) = node_ref(value.get("id")) else { continue };
        if kind == "StateMachineState" {
            if let Some(machine) = node_ref(value.get("parentStateMachineId")) {
                states.entry(machine).or_default().push(value);
            }
        }
        nodes.insert(id, (kind, value));
    }
    struct Walk<'a> {
        nodes: std::collections::HashMap<u64, (&'a str, &'a Value)>,
        states: std::collections::HashMap<u64, Vec<&'a Value>>,
        path: Vec<String>,
        /// The nodes on the path from the root to the one being visited.
        seen: std::collections::HashSet<u64>,
        /// Nodes visited: a branch that finds nothing is left again, so a bound keeps a tangled graph cheap.
        visits: usize,
    }
    impl Walk<'_> {
        fn any(&mut self, ids: impl IntoIterator<Item = Option<u64>>) -> Option<String> {
            ids.into_iter().find_map(|id| self.node(id?))
        }

        fn node(&mut self, id: u64) -> Option<String> {
            self.visits += 1;
            // `seen` is the path from the root: bounding it bounds the recursion (an overflow would abort).
            if self.visits > 100_000 || self.seen.len() >= MAX_GRAPH_DEPTH || !self.seen.insert(id) {
                return None;
            }
            let (kind, v) = *self.nodes.get(&id)?;
            let additive = || {
                v.get("additiveType").and_then(Value::as_str).is_some_and(|t| t != "None")
                    || v.get("animationContentAdditive").and_then(Value::as_bool) == Some(true)
            };
            let found = match kind {
                "SampleAnimationClip" if !additive() => {
                    v.get("animation").and_then(Value::as_str).map(str::to_string)
                }
                "BlendSpace_1D" if !additive() => {
                    // The item nearest a parameter of 0 (a locomotion blend's standing item).
                    let mut items: Vec<&Value> = v.get("items")?.as_array()?.iter().collect();
                    let at = |i: &Value| i.get("parameterValue").and_then(Value::as_f64).unwrap_or(f64::MAX).abs();
                    items.sort_by(|a, b| at(a).total_cmp(&at(b)));
                    items.iter().find_map(|i| i.get("animation").and_then(Value::as_str).map(str::to_string))
                }
                "StateMachine" => {
                    let states = self.states.get(&id).cloned().unwrap_or_default();
                    let entry = node_ref(v.get("entryState"));
                    let name = |s: &Value| s.get("debugName").and_then(Value::as_str).unwrap_or_default().to_ascii_lowercase();
                    let mut idle: Vec<&Value> = states
                        .iter()
                        .copied()
                        .filter(|s| name(s).contains("idle") && !NOT_IDLE.iter().any(|w| name(s).contains(w)))
                        .collect();
                    idle.sort_by_key(|s| (name(s) != "idle", node_ref(s.get("id")) != entry, name(s).len()));
                    let order: Vec<Option<u64>> = idle
                        .iter()
                        .map(|s| node_ref(s.get("id")))
                        .chain([entry])
                        .chain(states.iter().map(|s| node_ref(s.get("id"))))
                        .collect();
                    self.any(order)
                }
                "StateMachineState" | "Container" => {
                    let name = v.get("debugName").and_then(Value::as_str).unwrap_or_default().to_string();
                    self.path.push(name);
                    let found = self.any([node_ref(v.get("poseResult"))]);
                    if found.is_none() {
                        self.path.pop();
                    }
                    found
                }
                "PoseResult" => self.any([node_ref(v.get("input"))]),
                "SaveCachedPose" | "RetargetSolver" | "OffsetBone" | "ContainerInput" => {
                    self.any([node_ref(v.get("inputPose"))])
                }
                "UseCachedPose" => self.any([node_ref(v.get("cachedPose"))]),
                "LayerBlend" => self.any([node_ref(v.get("base"))]),
                "SelectPoseByBool" => self.any([node_ref(v.get("inputA")), node_ref(v.get("inputB"))]),
                "SelectPoseByParameterId" => {
                    let inputs: Vec<Option<u64>> =
                        v.get("inputPoses")?.as_array()?.iter().map(|i| node_ref(Some(i))).collect();
                    self.any(inputs)
                }
                _ => None,
            };
            if found.is_none() {
                self.seen.remove(&id);
            }
            found
        }
    }
    let root = node_ref(graph.get("rootNode"))?;
    let mut walk = Walk { nodes, states, path: Vec::new(), seen: Default::default(), visits: 0 };
    let animation = walk.node(root)?;
    Some(IdleClip { animation, states: walk.path.into_iter().filter(|s| !s.is_empty()).collect() })
}

/// The runtime graph a template plays: its AnimationGraphResourceComponent2's `animationGraph`.
pub fn template_graph(template: &Value) -> Option<String> {
    template.get("components")?.as_array()?.iter().find_map(|c| {
        (c.get("$type")?.as_str()? == "keen::ecs::AnimationGraphResourceComponent2")
            .then(|| c.get("$value")?.get("animationGraph")?.as_str().map(str::to_string))?
    })
}

fn mul(a: &Mat, b: &Mat) -> Mat {
    std::array::from_fn(|r| {
        std::array::from_fn(|c| {
            let t = if c == 3 { a[r][3] } else { 0.0 };
            a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c] + t
        })
    })
}

/// T * R * S.
fn local_matrix(j: &Joint) -> Mat {
    let [x, y, z, w] = j.rotation;
    let r = [
        [1.0 - 2.0 * (y * y + z * z), 2.0 * (x * y - z * w), 2.0 * (x * z + y * w)],
        [2.0 * (x * y + z * w), 1.0 - 2.0 * (x * x + z * z), 2.0 * (y * z - x * w)],
        [2.0 * (x * z - y * w), 2.0 * (y * z + x * w), 1.0 - 2.0 * (x * x + y * y)],
    ];
    std::array::from_fn(|row| {
        [r[row][0] * j.scale[0], r[row][1] * j.scale[1], r[row][2] * j.scale[2], j.position[row]]
    })
}

fn apply_point(m: &Mat, p: [f32; 3]) -> [f32; 3] {
    std::array::from_fn(|r| m[r][0] * p[0] + m[r][1] * p[1] + m[r][2] * p[2] + m[r][3])
}

fn apply_vector(m: &Mat, v: [f32; 3]) -> [f32; 3] {
    std::array::from_fn(|r| m[r][0] * v[0] + m[r][1] * v[1] + m[r][2] * v[2])
}

/// The joints' global transforms for local transforms `locals`.
pub fn globals(hierarchy: &Hierarchy, locals: &[Joint]) -> Vec<Mat> {
    let mut out: Vec<Mat> = Vec::with_capacity(locals.len());
    for (i, joint) in locals.iter().enumerate() {
        let local = local_matrix(joint);
        let global = match hierarchy.parents[i] {
            Some(p) => mul(&out[p], &local),
            None => local,
        };
        out.push(global);
    }
    out
}

/// The posed local transforms: the frame's values on the default pose, through `map` (the model hierarchy's joint
/// to the animation's, None when the animation has no such joint). With `rotations_only` (an animation made for
/// another hierarchy) the default positions and scales stay. Also gives which joints the frame moved.
pub fn posed_locals(hierarchy: &Hierarchy, frame: &Frame, map: &[Option<usize>], rotations_only: bool) -> (Vec<Joint>, Vec<bool>) {
    let mut moved = vec![false; hierarchy.default_pose.len()];
    let locals = hierarchy
        .default_pose
        .iter()
        .enumerate()
        .map(|(i, default)| {
            let mut joint = *default;
            let Some(Some(a)) = map.get(i) else { return joint };
            if let Some(Some(q)) = frame.rotation.get(*a) {
                joint.rotation = *q;
                moved[i] = true;
            }
            if !rotations_only {
                if let Some(Some(p)) = frame.position.get(*a) {
                    joint.position = *p;
                    moved[i] = true;
                }
                if let Some(Some(s)) = frame.scale.get(*a) {
                    joint.scale = *s;
                }
            }
            joint
        })
        .collect();
    (locals, moved)
}

/// The animation is for this hierarchy: its hierarchyHash is the hierarchy's, or 0 (some animations do not say, as
/// 437 of build 1287369's do) with as many joints.
pub fn animation_fits(animation: &Animation, hierarchy: &Hierarchy) -> bool {
    animation.hierarchy_hash == hierarchy_hash(&hierarchy.names)
        || (animation.hierarchy_hash == 0 && animation.joint_count == hierarchy.names.len())
}

/// How the model hierarchy's joints find the animation's: by number when the animation is for this hierarchy, else
/// by name through the animation's own hierarchy. None when neither fits; the bool says rotations only.
pub fn joint_map(model: &Hierarchy, animation: &Animation, other: Option<&Hierarchy>) -> Option<(Vec<Option<usize>>, bool)> {
    if animation_fits(animation, model) {
        let map = (0..model.names.len()).map(|i| (i < animation.joint_count).then_some(i)).collect();
        return Some((map, false));
    }
    let other = other.filter(|o| animation_fits(animation, o))?;
    let by_name: std::collections::HashMap<u32, usize> =
        other.names.iter().enumerate().filter(|(i, _)| *i < animation.joint_count).map(|(i, n)| (*n, i)).collect();
    let map: Vec<Option<usize>> = model.names.iter().map(|n| by_name.get(n).copied()).collect();
    map.iter().any(Option::is_some).then_some((map, true))
}

/// Joints to hide: left alone by the frame, and parked far from their parent in the default pose (more than
/// `far` apart), with every joint below them.
pub fn detached_joints(hierarchy: &Hierarchy, moved: &[bool], far: f32) -> Vec<bool> {
    let bind = globals(hierarchy, &hierarchy.default_pose);
    let mut out = vec![false; hierarchy.parents.len()];
    for i in 0..out.len() {
        out[i] = match hierarchy.parents[i] {
            Some(p) if out[p] => true,
            Some(p) => {
                let d: f32 = (0..3).map(|k| (bind[i][k][3] - bind[p][k][3]).powi(2)).sum::<f32>().sqrt();
                !moved[i] && d > far
            }
            None => false,
        };
    }
    out
}

/// One mesh's skinning: per vertex four joints of the model (indices into its skinning map) and their weights.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Skin {
    pub joints: Vec<[u16; 4]>,
    pub weights: Vec<[f32; 4]>,
}

/// Reads the skinning of `vertex_count` vertices from entry `first` of the skinning data.
pub fn decode_skin(skinning: &[u8], first: usize, vertex_count: usize) -> Result<Skin, String> {
    let end = first.checked_add(vertex_count).and_then(|e| e.checked_mul(8)).filter(|&e| e <= skinning.len());
    let Some(end) = end else {
        return Err(format!("{vertex_count} skinned vertices from {first} run past the skinning data"));
    };
    let bytes = &skinning[first * 8..end];
    Ok(Skin {
        joints: bytes.chunks_exact(8).map(|c| [c[0], c[1], c[2], c[3]].map(u16::from)).collect(),
        weights: bytes.chunks_exact(8).map(|c| [c[4], c[5], c[6], c[7]].map(|w| w as f32 / 255.0)).collect(),
    })
}

/// Moves the meshes' vertices from the bind pose to the pose whose joint transforms are `globals` (linear blend
/// skinning), and drops the triangles that touch a vertex held mostly by a hidden joint. `skinning_map` is the
/// model's (its joint i is the hierarchy's skinning_map[i]; empty: the same number). A vertex without weights stays
/// where it is.
pub fn skin_meshes(
    meshes: &mut [raster::Mesh],
    skins: &[Option<Skin>],
    hierarchy: &Hierarchy,
    skinning_map: &[u16],
    posed: &[Mat],
    hidden: &[bool],
) -> Result<usize, String> {
    let palette: Vec<Mat> = posed.iter().zip(&hierarchy.skin_to_joint).map(|(g, s)| mul(g, s)).collect();
    let joint = |j: u16| -> Result<usize, String> {
        let h = if skinning_map.is_empty() {
            j as usize
        } else {
            *skinning_map.get(j as usize).ok_or_else(|| format!("skin joint {j} is past the skinning map"))? as usize
        };
        if h < palette.len() { Ok(h) } else { Err(format!("skin joint {j} names hierarchy joint {h} of {}", palette.len())) }
    };
    let mut dropped = 0;
    for (mesh, skin) in meshes.iter_mut().zip(skins) {
        let Some(skin) = skin else { continue };
        if skin.joints.len() != mesh.positions.len() {
            return Err(format!("{} skinned vertices for {} vertices", skin.joints.len(), mesh.positions.len()));
        }
        let mut gone = vec![false; mesh.positions.len()];
        for v in 0..mesh.positions.len() {
            let (js, ws) = (skin.joints[v], skin.weights[v]);
            let total: f32 = ws.iter().sum();
            if total <= 0.0 {
                continue;
            }
            let mut m = [[0.0f32; 4]; 3];
            let mut heaviest = (0.0f32, 0usize);
            for k in 0..4 {
                if ws[k] <= 0.0 {
                    continue;
                }
                let h = joint(js[k])?;
                if ws[k] > heaviest.0 {
                    heaviest = (ws[k], h);
                }
                for r in 0..3 {
                    for c in 0..4 {
                        m[r][c] += palette[h][r][c] * ws[k] / total;
                    }
                }
            }
            gone[v] = hidden.get(heaviest.1).copied().unwrap_or(false);
            mesh.positions[v] = apply_point(&m, mesh.positions[v]);
            if let Some(n) = mesh.normals.get_mut(v) {
                let t = apply_vector(&m, *n);
                let l = (t[0] * t[0] + t[1] * t[1] + t[2] * t[2]).sqrt();
                if l > 0.0 && l.is_finite() {
                    *n = t.map(|c| c / l);
                }
            }
        }
        let before = mesh.triangles.len();
        mesh.triangles.retain(|t| t.iter().all(|&i| !gone[i as usize]));
        dropped += before - mesh.triangles.len();
    }
    Ok(dropped)
}

/// The identity transform per joint (the bind pose's palette is G * S = identity).
pub fn identity(n: usize) -> Vec<Mat> {
    vec![IDENTITY; n]
}

#[cfg(test)]
pub(crate) mod tests {
    use super::*;
    use serde_json::json;

    fn joint_json(q: Quat, p: [f32; 3]) -> Value {
        json!({"orientation": {"x": q[0], "y": q[1], "z": q[2], "w": q[3]},
               "position": {"x": p[0], "y": p[1], "z": p[2]}, "scale": {"x": 1.0, "y": 1.0, "z": 1.0}})
    }

    fn inverse_rigid(m: &Mat) -> Mat {
        // R^T and -R^T t
        let rt: [[f32; 3]; 3] = std::array::from_fn(|r| std::array::from_fn(|c| m[c][r]));
        let t = [m[0][3], m[1][3], m[2][3]];
        std::array::from_fn(|r| {
            [rt[r][0], rt[r][1], rt[r][2], -(rt[r][0] * t[0] + rt[r][1] * t[1] + rt[r][2] * t[2])]
        })
    }

    /// A three-joint arm along +X: the root at 0, a shoulder at x 1, a hand at x 2 (no rotations), and a weapon
    /// parked at x 5 under the hand. Its skin matrices are the default pose's inverse, as the game's are.
    pub(crate) fn arm() -> Value {
        let joints = [
            ([0.0, 0.0, 0.0, 1.0], [0.0, 0.0, 0.0]),
            ([0.0, 0.0, 0.0, 1.0], [1.0, 0.0, 0.0]),
            ([0.0, 0.0, 0.0, 1.0], [1.0, 0.0, 0.0]),
            ([0.0, 0.0, 0.0, 1.0], [3.0, 0.0, 0.0]),
        ];
        let h = Hierarchy {
            names: vec![11, 22, 33, 44],
            parents: vec![None, Some(0), Some(1), Some(2)],
            default_pose: joints.iter().map(|(q, p)| Joint { rotation: *q, position: *p, scale: [1.0; 3] }).collect(),
            skin_to_joint: vec![IDENTITY; 4],
        };
        let inv: Vec<Value> = globals(&h, &h.default_pose)
            .iter()
            .map(|g| {
                let m = inverse_rigid(g);
                json!({"rot": {"x": {"x": m[0][0], "y": m[1][0], "z": m[2][0]}, "y": {"x": m[0][1], "y": m[1][1], "z": m[2][1]},
                               "z": {"x": m[0][2], "y": m[1][2], "z": m[2][2]}},
                       "pos": {"x": m[0][3], "y": m[1][3], "z": m[2][3]}})
            })
            .collect();
        json!({"hierarchyId": "00000000-0000-0000-0000-000000000001", "jointNames": [11, 22, 33, 44],
               "jointParentIndices": [65535, 0, 1, 2], "jointCount": 4,
               "defaultPoseJoints": joints.iter().map(|(q, p)| joint_json(*q, *p)).collect::<Vec<_>>(),
               "skinToJointMatrices": inv})
    }

    /// Animation data blocks from bytes (padded to 16).
    fn blocks(mut bytes: Vec<u8>) -> Vec<Value> {
        while bytes.len() % 16 != 0 {
            bytes.push(0);
        }
        bytes.chunks(16).map(|c| json!({"data": c})).collect()
    }

    fn put16(out: &mut Vec<u8>, v: i32) {
        out.extend_from_slice(&(v as i16).to_le_bytes());
    }

    fn pad8(out: &mut Vec<u8>) {
        while out.len() % 8 != 0 {
            out.push(0);
        }
    }

    /// A segment for `arm()`'s four joints: the shoulder turned 90 degrees about +Z (keys at frames 0 and 3, the
    /// first key is the pose), the root constant; positions: the hand constant at x 1; no scales; joint 3 (the
    /// weapon) left alone.
    pub(crate) fn arm_animation(names: &[u32]) -> Value {
        let s = std::f32::consts::FRAC_1_SQRT_2;
        let mut d = Vec::new();
        // orientations: one varying joint (1), one constant (0)
        d.extend_from_slice(&0b1001u64.to_le_bytes());
        put16(&mut d, 1);
        for v in [0.0, 0.0, s, s, 0.0, 0.0, 0.0, 0.0] {
            put16(&mut d, (v * 32767.0f32).round() as i32);
        }
        for v in [0, 0, 0, 32767, 0, 0, 0, 0] {
            put16(&mut d, v);
        }
        put16(&mut d, 0);
        for v in [0, 0, 0, 32767] {
            put16(&mut d, v);
        }
        put16(&mut d, 2); // left alone: 2 and 3
        put16(&mut d, 2);
        put16(&mut d, 3);
        pad8(&mut d);
        // positions: joint 2 constant at (1, 0, 0) with a factor of 1/1000
        put16(&mut d, 2);
        for v in [1000, 0, 0] {
            put16(&mut d, v);
        }
        put16(&mut d, 3);
        for j in [0, 1, 3] {
            put16(&mut d, j);
        }
        pad8(&mut d);
        // scales: none used
        put16(&mut d, 4);
        for j in 0..4 {
            put16(&mut d, j);
        }
        pad8(&mut d);
        json!({"hierarchyHash": hierarchy_hash(names), "positionFactor": 0.001, "positionTangent": 0.0,
               "scaleFactor": 0.001, "fps": 60, "frameCount": 4, "jointCount": 4, "flags": 0,
               "headers": [{"dataOffset": 0, "startTime": 0, "endTime": 3,
                            "usedOrientationJoints": 2, "nonConstOrientationJoints": 1,
                            "usedPositionJoints": 1, "nonConstPositionJoints": 0,
                            "usedScaleJoints": 0, "nonConstScaleJoints": 0}],
               "data": blocks(d)})
    }

    fn close(a: [f32; 3], b: [f32; 3]) -> bool {
        (0..3).all(|k| (a[k] - b[k]).abs() < 1e-3)
    }

    #[test]
    fn a_hierarchy_is_read_and_its_default_pose_undoes_its_skin_matrices() {
        let h = parse_hierarchy(&arm()).unwrap();
        assert_eq!(h.names, [11, 22, 33, 44]);
        assert_eq!(h.parents, [None, Some(0), Some(1), Some(2)]);
        let g = globals(&h, &h.default_pose);
        assert!(close([g[3][0][3], g[3][1][3], g[3][2][3]], [5.0, 0.0, 0.0]));
        for (g, s) in g.iter().zip(&h.skin_to_joint) {
            let m = mul(g, s);
            for r in 0..3 {
                for c in 0..4 {
                    assert!((m[r][c] - IDENTITY[r][c]).abs() < 1e-5, "{m:?}");
                }
            }
        }
    }

    #[test]
    fn a_bad_hierarchy_is_an_error() {
        let mut bad = arm();
        bad["jointParentIndices"] = json!([65535, 2, 1, 2]);
        assert!(parse_hierarchy(&bad).unwrap_err().contains("parent"));
        let mut short = arm();
        short["skinToJointMatrices"].as_array_mut().unwrap().pop();
        assert!(parse_hierarchy(&short).unwrap_err().contains("differ"));
    }

    #[test]
    fn the_hierarchy_hash_is_fnv1a_over_the_names() {
        // FNV-1a 64 of no bytes is its offset basis; of the bytes 01 00 00 00 (the name 1, little-endian):
        assert_eq!(hierarchy_hash(&[]), 0xcbf2_9ce4_8422_2325);
        assert_eq!(hierarchy_hash(&[1]), 0xad2a_ca77_4798_5764);
    }

    #[test]
    fn the_first_frame_is_the_first_key_and_the_constants() {
        let h = parse_hierarchy(&arm()).unwrap();
        let a = parse_animation(&arm_animation(&h.names)).unwrap();
        let f = first_frame(&a).unwrap();
        let s = std::f32::consts::FRAC_1_SQRT_2;
        let q = f.rotation[1].unwrap();
        assert!((q[2] - s).abs() < 1e-3 && (q[3] - s).abs() < 1e-3, "{q:?}");
        assert_eq!(f.rotation[0], Some([0.0, 0.0, 0.0, 1.0]));
        assert_eq!((f.rotation[2], f.rotation[3]), (None, None));
        assert!(close(f.position[2].unwrap(), [1.0, 0.0, 0.0]));
        assert_eq!(f.position[3], None);
        assert!(f.scale.iter().all(Option::is_none));
    }

    #[test]
    fn cut_or_inconsistent_animation_data_is_an_error_not_a_panic() {
        let h = parse_hierarchy(&arm()).unwrap();
        let good = arm_animation(&h.names);
        let a = parse_animation(&good).unwrap();
        for cut in [0, 8, 20, 40, a.data.len() / 2] {
            let mut short = a.clone();
            short.data.truncate(cut);
            assert!(first_frame(&short).is_err(), "cut at {cut}");
        }
        let mut wrong = good.clone();
        wrong["headers"][0]["usedOrientationJoints"] = json!(3);
        assert!(first_frame(&parse_animation(&wrong).unwrap()).is_err());
        let mut many = good.clone();
        many["jointCount"] = json!(MAX_JOINTS + 1);
        assert!(parse_animation(&many).is_err());
    }

    #[test]
    fn the_pose_turns_the_arm_and_the_skin_follows() {
        let h = parse_hierarchy(&arm()).unwrap();
        let a = parse_animation(&arm_animation(&h.names)).unwrap();
        let f = first_frame(&a).unwrap();
        let (map, rotations_only) = joint_map(&h, &a, None).unwrap();
        assert!(!rotations_only);
        let (locals, moved) = posed_locals(&h, &f, &map, rotations_only);
        assert_eq!(moved, [true, true, true, false]);
        let posed = globals(&h, &locals);
        // The shoulder at x 1 turned 90 degrees about +Z: the hand goes to (1, 1, 0).
        assert!(close([posed[2][0][3], posed[2][1][3], posed[2][2][3]], [1.0, 1.0, 0.0]), "{:?}", posed[2]);
        // A vertex at the hand (x 2) held by the hand, one at x 0.5 held by the root, one without weights.
        let mut mesh = raster::Mesh {
            positions: vec![[2.0, 0.0, 0.0], [0.5, 0.0, 0.0], [7.0, 0.0, 0.0]],
            normals: vec![[1.0, 0.0, 0.0]; 3],
            triangles: vec![[0, 1, 2]],
            ..Default::default()
        };
        let skin = Skin { joints: vec![[2, 0, 0, 0], [0, 0, 0, 0], [0; 4]], weights: vec![[1.0, 0.0, 0.0, 0.0], [1.0, 0.0, 0.0, 0.0], [0.0; 4]] };
        let hidden = detached_joints(&h, &moved, 2.0);
        assert_eq!(hidden, [false, false, false, true], "the weapon parked 3 from the hand");
        let dropped = skin_meshes(std::slice::from_mut(&mut mesh), &[Some(skin)], &h, &[], &posed, &hidden).unwrap();
        assert_eq!(dropped, 0);
        assert!(close(mesh.positions[0], [1.0, 1.0, 0.0]), "{:?}", mesh.positions[0]);
        assert!(close(mesh.positions[1], [0.5, 0.0, 0.0]));
        assert!(close(mesh.positions[2], [7.0, 0.0, 0.0]), "no weights: unmoved");
        assert!(close(mesh.normals[0], [0.0, 1.0, 0.0]), "the normal turns too: {:?}", mesh.normals[0]);
    }

    #[test]
    fn triangles_held_by_a_hidden_joint_are_dropped() {
        let h = parse_hierarchy(&arm()).unwrap();
        let mut mesh = raster::Mesh {
            positions: vec![[5.0, 0.0, 0.0], [5.0, 1.0, 0.0], [5.0, 0.0, 1.0], [0.0, 0.0, 0.0]],
            triangles: vec![[0, 1, 2], [0, 1, 3]],
            ..Default::default()
        };
        // Through a skinning map: the model's joint 0 is the hierarchy's 3 (the weapon), its joint 1 the root.
        let skin = Skin { joints: vec![[0, 0, 0, 0], [0, 1, 0, 0], [0; 4], [1, 0, 0, 0]],
                          weights: vec![[1.0, 0.0, 0.0, 0.0], [0.6, 0.4, 0.0, 0.0], [1.0, 0.0, 0.0, 0.0], [1.0, 0.0, 0.0, 0.0]] };
        let hidden = vec![false, false, false, true];
        let bind = globals(&h, &h.default_pose);
        let dropped = skin_meshes(std::slice::from_mut(&mut mesh), &[Some(skin)], &h, &[3, 0], &bind, &hidden).unwrap();
        assert_eq!(dropped, 2, "both touch the weapon's vertices");
        assert!(mesh.triangles.is_empty());
        let bad = Skin { joints: vec![[5, 0, 0, 0]], weights: vec![[1.0, 0.0, 0.0, 0.0]] };
        let mut one = raster::Mesh { positions: vec![[0.0; 3]], ..Default::default() };
        assert!(skin_meshes(std::slice::from_mut(&mut one), &[Some(bad)], &h, &[3, 0], &bind, &hidden).is_err());
    }

    #[test]
    fn another_hierarchys_animation_maps_by_name_and_turns_only() {
        let h = parse_hierarchy(&arm()).unwrap();
        // The animation's hierarchy names the joints in another order, without the weapon.
        let mut other = h.clone();
        other.names = vec![22, 11, 33];
        let a = parse_animation(&arm_animation(&[22, 11, 33])).unwrap();
        assert!(joint_map(&h, &a, None).is_none(), "neither hierarchy fits without the other");
        let (map, rotations_only) = joint_map(&h, &a, Some(&other)).unwrap();
        assert!(rotations_only);
        assert_eq!(map, [Some(1), Some(0), Some(2), None]);
        // An animation that names no hierarchy (hash 0) fits one of as many joints.
        let mut unnamed = arm_animation(&h.names);
        unnamed["hierarchyHash"] = serde_json::json!(0);
        let unnamed = parse_animation(&unnamed).unwrap();
        assert!(animation_fits(&unnamed, &h));
        assert_eq!(joint_map(&h, &unnamed, None).map(|(m, r)| (m.len(), r)), Some((4, false)));
        assert!(!animation_fits(&unnamed, &other), "three joints, not four");
    }

    #[test]
    fn skin_data_reads_joints_and_weights() {
        let bytes = [1, 2, 3, 4, 255, 0, 0, 0, 9, 8, 0, 0, 128, 127, 0, 0];
        let skin = decode_skin(&bytes, 1, 1).unwrap();
        assert_eq!(skin.joints, [[9, 8, 0, 0]]);
        assert!((skin.weights[0][0] - 128.0 / 255.0).abs() < 1e-6);
        assert!(decode_skin(&bytes, 1, 2).is_err());
        assert!(decode_skin(&bytes, usize::MAX, 2).is_err());
    }

    fn clip(id: u64, anim: &str, additive: bool) -> Value {
        json!({"$type": "keen::anim_graph::runtime_graph::SampleAnimationClipNodeDefinition",
               "$value": {"id": {"value": id}, "animation": anim, "additiveType": if additive { "Additive" } else { "None" },
                          "animationContentAdditive": false}})
    }

    fn node(kind: &str, value: Value) -> Value {
        json!({"$type": format!("keen::anim_graph::runtime_graph::{kind}NodeDefinition"), "$value": value})
    }

    #[test]
    fn the_idle_clip_is_found_through_layers_and_states() {
        // root -> layer (base: machine, layer: an additive face) ; machine: entry "Spawn", states "Spawn", "Idle"
        let graph = json!({"rootNode": {"value": 1}, "nodeDefinitions": [
            node("PoseResult", json!({"id": {"value": 1}, "input": {"value": 2}})),
            node("LayerBlend", json!({"id": {"value": 2}, "base": {"value": 3}, "layer": {"value": 9}})),
            node("StateMachine", json!({"id": {"value": 3}, "debugName": "Main", "entryState": {"value": 4}})),
            node("StateMachineState", json!({"id": {"value": 4}, "debugName": "Spawn", "parentStateMachineId": {"value": 3}, "poseResult": {"value": 5}})),
            node("PoseResult", json!({"id": {"value": 5}, "input": {"value": 6}})),
            clip(6, "spawn-anim", false),
            node("StateMachineState", json!({"id": {"value": 7}, "debugName": "Idle", "parentStateMachineId": {"value": 3}, "poseResult": {"value": 8}})),
            node("PoseResult", json!({"id": {"value": 8}, "input": {"value": 10}})),
            clip(9, "face", true),
            node("SelectPoseByBool", json!({"id": {"value": 10}, "inputA": {"value": 11}, "inputB": {"value": 12}})),
            clip(11, "additive-a", true),
            clip(12, "idle-anim", false),
        ]});
        let found = idle_clip(&graph).unwrap();
        assert_eq!(found.animation, "idle-anim");
        assert_eq!(found.states, ["Idle"]);
        // Without an idle state, the entry state's clip; a dying "idle" is not one.
        let mut entry = graph.clone();
        entry["nodeDefinitions"][6]["$value"]["debugName"] = json!("Die_Idle");
        assert_eq!(idle_clip(&entry).unwrap().animation, "spawn-anim");
        // Nothing to play: None, not a loop forever.
        let empty = json!({"rootNode": {"value": 1}, "nodeDefinitions": [
            node("PoseResult", json!({"id": {"value": 1}, "input": {"value": 1}}))]});
        assert_eq!(idle_clip(&empty), None);
    }

    #[test]
    fn a_graph_nested_too_deep_is_given_up_not_a_stack_overflow() {
        // A chain of pose results (fewer than the visit bound) with a clip at its end: a hostile or broken graph
        // must not take the renderer's stack (an overflow aborts the process; no catch_unwind stops it).
        let chain = |depth: u64| {
            let mut defs: Vec<Value> =
                (1..depth).map(|i| node("PoseResult", json!({"id": {"value": i}, "input": {"value": i + 1}}))).collect();
            defs.push(clip(depth, "deep-anim", false));
            json!({"rootNode": {"value": 1}, "nodeDefinitions": defs})
        };
        assert_eq!(idle_clip(&chain(50_000)), None);
        // A deep but sane graph still plays its clip.
        assert_eq!(idle_clip(&chain(MAX_GRAPH_DEPTH as u64)).map(|c| c.animation).as_deref(), Some("deep-anim"));
    }

    #[test]
    fn a_templates_graph_is_its_graph_component() {
        let t = json!({"components": [{"$type": "keen::ecs::Actor", "$value": {}},
            {"$type": "keen::ecs::AnimationGraphResourceComponent2", "$value": {"animationGraph": "fe9b5722-e7be-4132-92c7-ad53279a5829"}}]});
        assert_eq!(template_graph(&t).as_deref(), Some("fe9b5722-e7be-4132-92c7-ad53279a5829"));
        assert_eq!(template_graph(&json!({"components": []})), None);
    }
}

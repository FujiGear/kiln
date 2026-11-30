// SPDX-License-Identifier: GPL-3.0-or-later
// From matenm/emf-enshrouded v0.6.0 src/content/src/portraits/game.rs (MIT source).
// Copyright (c) 2026 EMF contributors; licenses/EMF-LICENSE.txt.
// Combined with the GPL-3.0-or-later EML archive reader only in this GPL component.
//! The game's archive as a portrait source: records, render data and albedo mips read from `<game>\<name>.kfc` and
//! its containers, read-only, with EML's reader (third_party/eml, kfc).
//!
//! Part of emf_content.dll, which as a whole is GPL-3.0-or-later (README.md).

use std::collections::HashMap;
use std::io::{Read, Seek, SeekFrom};
use std::path::Path;

use kfc::container::{KFCCursor, KFCFile, KFCReader};
use kfc::guid::{ContentHash, Guid, ResourceId};
use kfc::reflection::{LookupKey, TypeRegistry};
use kfc::resource::value::{ConversionOptions, Value};

use super::model::{self, MaterialSlot, RenderModelInfo, TextureInfo};
use super::{Inputs, Source, Style, TEXTURE_SIDE, Target, pose, raster};

const TEMPLATE: &str = "keen::ecs::TemplateResource";
const RENDER_MODEL: &str = "keen::RenderModel";
const MATERIAL: &str = "keen::RenderMaterialResource";
// Kiln: the pack style's pose (pose.rs)
const HIERARCHY: &str = "keen::ModelHierarchyResource";
const GRAPH: &str = "keen::anim_graph::runtime_graph::AnimationGraphResource2_0";
const ANIMATION: &str = "keen::JointAnimation";

/// A render model's records, read for its inputs and kept for drawing it.
struct Records {
    info: RenderModelInfo,
    /// Per material slot: the slot, its material's flags, and its albedo texture.
    materials: Vec<(MaterialSlot, Vec<String>, Option<TextureInfo>)>,
    /// Kiln: in the pack style, the model's skeleton and the idle animation to pose it with.
    pose: Option<PoseRecords>,
}

/// Kiln: what posing a model reads.
struct PoseRecords {
    /// None when it could not be read (the note says why).
    hierarchy: Option<pose::Hierarchy>,
    /// The animation, and the hierarchy it was made for when that is not the model's.
    animation: Option<(pose::Animation, Option<pose::Hierarchy>)>,
    /// Why the model is drawn in its bind pose, when it is.
    note: Option<String>,
}

/// The game's archive, opened read-only.
pub struct Archive {
    cursor: KFCCursor<KFCReader>,
    types: TypeRegistry,
    records: HashMap<String, Records>,
}

/// The game's types: from the game's exe (EML's reader, about 0.2 s), else from EML's own cache of them
/// (`.cache\types.json`) when it was made from this archive's version.
fn load_types(game_dir: &Path, file_name: &str) -> Result<TypeRegistry, String> {
    let exe = game_dir.join(format!("{file_name}.exe"));
    let from_exe = match TypeRegistry::load_from_executable(&exe) {
        Ok(types) => return Ok(types),
        Err(e) => format!("{}: {e}", exe.display()),
    };
    let cache = game_dir.join(".cache").join("types.json");
    let version = KFCFile::get_version_tag(game_dir.join(format!("{file_name}.kfc"))).ok();
    let cached = std::fs::read(&cache).ok().and_then(|bytes| serde_json::from_slice::<TypeRegistry>(&bytes).ok());
    match (cached, version) {
        (Some(types), Some(version)) if types.version == version => Ok(types),
        _ => Err(format!("the game's types could not be read ({from_exe}; no current {})", cache.display())),
    }
}

/// FNV-1a, 64 bits: the records' fingerprint in the index.
fn fnv64(parts: &[&[u8]]) -> String {
    let mut hash: u64 = 0xcbf2_9ce4_8422_2325;
    for part in parts {
        for &b in part.iter().chain((part.len() as u64).to_le_bytes().iter()) {
            hash ^= b as u64;
            hash = hash.wrapping_mul(0x0100_0000_01b3);
        }
    }
    format!("{hash:016x}")
}

impl Archive {
    /// Opens `<game_dir>\<file_name>.kfc` and reads the game's types.
    pub fn open(game_dir: &Path, file_name: &str) -> Result<Self, String> {
        let kfc = game_dir.join(format!("{file_name}.kfc"));
        if !kfc.is_file() {
            return Err(format!("No {file_name}.kfc in {}", game_dir.display()));
        }
        let reader = KFCReader::new(game_dir, file_name).map_err(|e| format!("{}: {e}", kfc.display()))?;
        let cursor = reader.into_cursor().map_err(|e| format!("{}: {e}", kfc.display()))?;
        let types = load_types(game_dir, file_name)?;
        Ok(Archive { cursor, types, records: HashMap::new() })
    }

    /// A record by type and GUID, as JSON (enums and flags by name, GUIDs as text), and its bytes.
    fn record(&mut self, type_name: &str, guid: &str) -> Result<(serde_json::Value, Vec<u8>), String> {
        let parsed = Guid::parse(guid).ok_or_else(|| format!("{guid} is not a GUID"))?;
        let ty = self
            .types
            .get_by_name(LookupKey::Qualified(type_name))
            .ok_or_else(|| format!("the game's types have no {type_name}"))?;
        let id = ResourceId::new(parsed, ty.qualified_hash, 0);
        let bytes = self
            .cursor
            .read_resource(&id)
            .map_err(|e| format!("{type_name} {guid}: {e}"))?
            .ok_or_else(|| format!("no {type_name} {guid} in the game's archive"))?;
        let value = Value::from_bytes_with_options(&self.types, ty, &bytes, ConversionOptions::HUMAN_READABLE)
            .map_err(|e| format!("{type_name} {guid}: {e}"))?;
        let json = serde_json::to_value(&value).map_err(|e| format!("{type_name} {guid}: {e}"))?;
        Ok((json, bytes))
    }

    /// The bytes of one mip level of a texture, read from its content without reading the rest.
    fn read_level(&self, texture: &TextureInfo, pick: model::MipPick) -> Result<Vec<u8>, String> {
        let name = &texture.debug_name;
        let content = self
            .cursor
            .open_content(&texture.content)
            .map_err(|e| format!("{name}: {e}"))?
            .ok_or_else(|| format!("{name}: its content {} is not in the game's archive", texture.content))?;
        let mut file = content.into_inner();
        file.seek(SeekFrom::Current(pick.offset as i64)).map_err(|e| format!("{name}: {e}"))?;
        let mut bytes = vec![0u8; pick.len as usize];
        file.read_exact(&mut bytes).map_err(|e| format!("{name}: {e}"))?;
        Ok(bytes)
    }
}

/// Reads one mip level's bytes from a texture's content.
type ReadLevel<'a> = dyn FnMut(&TextureInfo, model::MipPick) -> Result<Vec<u8>, String> + 'a;

/// A material's albedo, decoded at the mip level `model::pick_mip` gives for TEXTURE_SIDE (never over
/// `model::MAX_DECODED_SIDE` px), as sRGB RGBA8.
fn decode_albedo(texture: &TextureInfo, read: &mut ReadLevel) -> Result<raster::Texture, String> {
    let name = &texture.debug_name;
    let pick = model::pick_mip(texture, TEXTURE_SIDE).ok_or_else(|| {
        format!(
            "{name}: no mip level of at most {} px found in its content ({} x {} {})",
            model::MAX_DECODED_SIDE,
            texture.width,
            texture.height,
            texture.format
        )
    })?;
    let bytes = read(texture, pick)?;
    let format: kfc::content::image::PixelFormat =
        serde_json::from_value(serde_json::Value::String(texture.format.clone()))
            .map_err(|_| format!("{name}: an unknown pixel format {}", texture.format))?;
    let mut rgba = vec![0u8; pick.width as usize * pick.height as usize * 4];
    kfc::content::image::decode(format, pick.width as usize, pick.height as usize, &bytes, &mut rgba)
        .map_err(|e| format!("{name}: {e}"))?;
    Ok(raster::Texture { width: pick.width, height: pick.height, rgba })
}

/// Material slot `i` for the renderer: its albedo decoded, or plain with a note when it has none or the albedo was not
/// decoded.
fn material(
    i: usize,
    slot: &MaterialSlot,
    flags: &[String],
    albedo: Option<&TextureInfo>,
    read: &mut ReadLevel,
    notes: &mut Vec<String>,
) -> raster::Material {
    let has = |flag: &str| flags.iter().any(|f| f == flag);
    let texture = match albedo {
        None => {
            notes.push(format!("material {i} has no albedo texture: drawn plain"));
            None
        }
        Some(t) => match decode_albedo(t, read) {
            Ok(texture) => Some(texture),
            Err(e) => {
                notes.push(format!("material {i}'s albedo was not decoded, drawn plain: {e}"));
                None
            }
        },
    };
    raster::Material {
        texture,
        alpha_cut: slot.alpha_tested || has("AlphaTested"),
        double_sided: slot.double_sided || has("DoubleSided"),
    }
}

impl Archive {
    /// Kiln: the pack style's pose records for a model of `info` played by `template` (None: a model named alone),
    /// and their bytes for the records' hash. A pose that cannot be read is no error: the model is drawn in its bind
    /// pose and the note says why.
    fn pose_records(
        &mut self,
        info: &RenderModelInfo,
        template: Option<&serde_json::Value>,
    ) -> Result<(Option<PoseRecords>, Option<String>, Vec<Vec<u8>>), String> {
        let Some(hierarchy_guid) = info.hierarchy.clone() else {
            let note = Some("a static model (no skeleton): drawn as stored".to_string());
            return Ok((Some(PoseRecords { hierarchy: None, animation: None, note }), None, Vec::new()));
        };
        let read = self.record(HIERARCHY, &hierarchy_guid).and_then(|(record, bytes)| {
            pose::parse_hierarchy(&record).map(|h| (h, bytes)).map_err(|e| format!("hierarchy {hierarchy_guid}: {e}"))
        });
        let (hierarchy, bytes) = match read {
            Ok(found) => found,
            Err(e) => {
                let note = Some(format!("drawn in its bind pose: {e}"));
                return Ok((Some(PoseRecords { hierarchy: None, animation: None, note }), None, Vec::new()));
            }
        };
        let mut parts = vec![bytes];
        let bind = |note: String, parts| {
            Ok((Some(PoseRecords { hierarchy: Some(hierarchy.clone()), animation: None, note: Some(note) }), None, parts))
        };
        let Some(graph_guid) = template.and_then(pose::template_graph) else {
            return bind("no animation graph: drawn in its bind pose".into(), parts);
        };
        let (graph, bytes) = match self.record(GRAPH, &graph_guid) {
            Ok(found) => found,
            Err(e) => return bind(format!("drawn in its bind pose: {e}"), parts),
        };
        parts.push(bytes);
        let Some(clip) = pose::idle_clip(&graph) else {
            return bind(format!("graph {graph_guid} plays no idle clip: drawn in its bind pose"), parts);
        };
        let (record, bytes) = match self.record(ANIMATION, &clip.animation) {
            Ok(found) => found,
            Err(e) => return bind(format!("drawn in its bind pose: {e}"), parts),
        };
        parts.push(bytes);
        let animation = match pose::parse_animation(&record) {
            Ok(a) => a,
            Err(e) => return bind(format!("animation {}: {e}: drawn in its bind pose", clip.animation), parts),
        };
        let mut other = None;
        if !pose::animation_fits(&animation, &hierarchy) {
            if let Some(guid) = graph.get("hierarchy").and_then(serde_json::Value::as_str) {
                if let Ok((record, bytes)) = self.record(HIERARCHY, guid) {
                    parts.push(bytes);
                    other = pose::parse_hierarchy(&record).ok();
                }
            }
        }
        let name = format!("{} ({})", clip.animation, clip.states.join("/"));
        Ok((Some(PoseRecords { hierarchy: Some(hierarchy), animation: Some((animation, other)), note: None }), Some(name), parts))
    }
}

/// Kiln: a texture drawn in grey, to be coloured: its visible texels' mean chroma (the largest channel less the
/// smallest) is under 12 of 255.
fn greyscale(texture: &raster::Texture) -> bool {
    let (mut sum, mut n) = (0u64, 0u64);
    for p in texture.rgba.chunks_exact(4).filter(|p| p[3] >= 128) {
        sum += (p[0].max(p[1]).max(p[2]) - p[0].min(p[1]).min(p[2])) as u64;
        n += 1;
    }
    n > 0 && sum < 12 * n
}

/// Kiln: the pack style's vertex colours: kept on alpha-tested cards drawn in grey (fur and hair tufts), whose colour
/// is in them; cleared elsewhere, where they are masks (a robe's (3, 3, 3) would draw it black).
fn keep_card_colours(meshes: &mut [raster::Mesh], materials: &[raster::Material]) {
    for mesh in meshes {
        if !materials.get(mesh.material).is_some_and(|m| m.alpha_cut && m.texture.as_ref().is_some_and(greyscale)) {
            mesh.colors.clear();
        }
    }
}

/// Kiln: poses the decoded meshes (record meshes `from`) for the pack style. On a failure the meshes stay in the bind
/// pose and a note says why.
fn pose_meshes(
    meshes: &mut Vec<raster::Mesh>,
    from: &[usize],
    info: &RenderModelInfo,
    blob: &[u8],
    records: &PoseRecords,
    notes: &mut Vec<String>,
) {
    if let Some(note) = &records.note {
        notes.push(note.clone());
    }
    let (Some((animation, other)), Some(h)) = (&records.animation, &records.hierarchy) else { return };
    let posed = || -> Result<(Vec<raster::Mesh>, usize), String> {
        let frame = pose::first_frame(animation)?;
        let (map, rotations_only) = pose::joint_map(h, animation, other.as_ref())
            .ok_or("the idle animation is for another skeleton")?;
        let (locals, moved) = pose::posed_locals(h, &frame, &map, rotations_only);
        let globals = pose::globals(h, &locals);
        let skins = from.iter().map(|&i| model::decode_mesh_skin(info, blob, i)).collect::<Result<Vec<_>, _>>()?;
        if skins.iter().all(Option::is_none) {
            return Err("the model has no skinning data".into());
        }
        // A joint parked further than this from its parent and left alone by the animation is hidden.
        let (mut lo, mut hi) = ([f32::INFINITY; 3], [f32::NEG_INFINITY; 3]);
        for p in meshes.iter().flat_map(|m| &m.positions) {
            for k in 0..3 {
                lo[k] = lo[k].min(p[k]);
                hi[k] = hi[k].max(p[k]);
            }
        }
        let size = (0..3).map(|k| hi[k] - lo[k]).fold(0.0f32, f32::max);
        let hidden = pose::detached_joints(h, &moved, 0.3 * size);
        let mut out = meshes.clone();
        let before: usize = out.iter().map(|m| m.triangles.len()).sum();
        let dropped = pose::skin_meshes(&mut out, &skins, h, &info.skinning_map, &globals, &hidden)?;
        if dropped * 5 > before * 2 {
            // Hiding would take most of the model: something else is parked there. Keep everything.
            let mut kept = meshes.clone();
            pose::skin_meshes(&mut kept, &skins, h, &info.skinning_map, &globals, &vec![false; hidden.len()])?;
            return Ok((kept, 0));
        }
        Ok((out, dropped))
    };
    match posed() {
        Ok((posed, dropped)) => {
            *meshes = posed;
            if dropped > 0 {
                notes.push(format!("{dropped} triangles of parked attachments hidden"));
            }
        }
        Err(e) => notes.push(format!("drawn in its bind pose: {e}")),
    }
}

impl Source for Archive {
    fn inputs(&mut self, target: &Target, style: Style) -> Result<Inputs, String> {
        let mut template_record = None;
        let model_guid = match target {
            Target::Model(guid) => guid.clone(),
            Target::Template(guid) => {
                let (template, _) = self.record(TEMPLATE, guid)?;
                let model = model::template_model(&template).map_err(|e| format!("template {guid}: {e}"))?;
                template_record = Some(template);
                model
            }
        };
        let (record, record_bytes) = self.record(RENDER_MODEL, &model_guid)?;
        let info = model::parse_render_model(&record).map_err(|e| format!("render model {model_guid}: {e}"))?;
        if info.meshes.len()>1024 || info.materials.len()>256 || info.meshes.iter().map(|m|m.vertex_count as u64).sum::<u64>()>1_000_000 ||
            info.meshes.iter().map(|m|m.index_count as u64).sum::<u64>()>3_000_000 {
            return Err("portrait model exceeds the mesh/vertex/index budget".into());
        }
        let mut materials = Vec::with_capacity(info.materials.len());
        let mut material_bytes = Vec::new();
        for slot in &info.materials {
            let Some(guid) = &slot.material else {
                materials.push((slot.clone(), Vec::new(), None));
                continue;
            };
            let (material, bytes) = self.record(MATERIAL, guid)?;
            let flags = material
                .get("flags")
                .and_then(serde_json::Value::as_array)
                .map(|a| a.iter().filter_map(|f| f.as_str().map(str::to_string)).collect())
                .unwrap_or_default();
            let albedo = model::material_albedo(&material).map_err(|e| format!("material {guid}: {e}"))?;
            materials.push((slot.clone(), flags, albedo));
            material_bytes.push(bytes);
        }
        let (pose, pose_name, pose_bytes) = match style {
            Style::Emf => (None, None, Vec::new()),
            Style::Pack => self.pose_records(&info, template_record.as_ref())?,
        };
        let mut parts: Vec<&[u8]> = vec![&record_bytes];
        parts.extend(material_bytes.iter().map(Vec::as_slice));
        parts.extend(pose_bytes.iter().map(Vec::as_slice));
        let inputs = Inputs {
            model: model_guid.clone(),
            name: info.debug_name.clone(),
            render_data: info.render_data.to_string(),
            albedo: materials.iter().map(|(_, _, t)| t.as_ref().map(|t| t.content.to_string())).collect(),
            records: fnv64(&parts),
            pose: pose_name,
        };
        self.records.insert(model_guid, Records { info, materials, pose });
        Ok(inputs)
    }

    fn model(&mut self, inputs: &Inputs, style: Style) -> Result<(raster::Model, Vec<String>), String> {
        let records = self
            .records
            .remove(&inputs.model)
            .ok_or_else(|| format!("render model {}: its records were not read first", inputs.model))?;
        let hash: ContentHash = records.info.render_data;
        if hash.size()>256*1024*1024 {return Err("portrait render data exceeds 256 MiB".into());}
        let blob = self
            .cursor
            .read_content(&hash)
            .map_err(|e| format!("{}: render data: {e}", inputs.name))?
            .ok_or_else(|| format!("{}: its render data {hash} is not in the game's archive", inputs.name))?;
        let (mut meshes, from, mut notes) =
            model::decode_lod0_meshes(&records.info, &blob).map_err(|e| format!("{}: {e}", inputs.name))?;
        let mut read = |texture: &TextureInfo, pick| self.read_level(texture, pick);
        let materials: Vec<raster::Material> = records
            .materials
            .iter()
            .enumerate()
            .map(|(i, (slot, flags, albedo))| material(i, slot, flags, albedo.as_ref(), &mut read, &mut notes))
            .collect();
        if style == Style::Pack {
            keep_card_colours(&mut meshes, &materials);
            if let Some(pose) = &records.pose {
                pose_meshes(&mut meshes, &from, &records.info, &blob, pose, &mut notes);
            }
        }
        Ok((raster::Model { meshes, materials }, notes))
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::portraits::{Request, Status, run};

    /// The game's wolf: its render model, and the template of the early-game wolf that uses it.
    const WOLF_MODEL: &str = "91e2d4cc-01c9-4203-a92e-b08769364522";
    const WOLF_TEMPLATE: &str = "478381c5-585f-4264-b373-dbb1ea596eca";

    #[test]
    fn a_folder_without_the_archive_is_an_error_that_names_it() {
        let dir = std::env::temp_dir().join(format!("emf_portraits_noarchive_{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let error = Archive::open(&dir, "enshrouded").err().expect("an error");
        let _ = std::fs::remove_dir_all(&dir);
        assert!(error.contains("enshrouded") && error.contains(dir.to_str().unwrap()), "{error}");
        let error = Archive::open(Path::new("Z:\\no\\such\\folder"), "enshrouded").err().expect("an error");
        assert!(error.contains("Z:\\no\\such\\folder"), "{error}");
    }

    fn plain_slot() -> MaterialSlot {
        MaterialSlot { material: None, alpha_tested: false, double_sided: false }
    }

    fn bc7_albedo(side: u32, content: u32, mip_chain: Vec<(u64, u64)>) -> TextureInfo {
        TextureInfo {
            debug_name: "synthetic_albedo_map_0".into(),
            width: side,
            height: side,
            format: "BC7_srgb_block".into(),
            content: ContentHash::new(content, 1, 2, 3),
            mip_chain,
        }
    }

    #[test]
    fn an_albedo_without_a_level_of_at_most_512_px_is_drawn_plain_with_a_note() {
        // One range that holds only a 4096 px level 0: 16 MB of BC7, 64 MB decoded, 256 MB as the renderer's texels.
        let texture = bc7_albedo(4096, 16777216, vec![(0, 16777216)]);
        let mut asked = Vec::new();
        let mut notes = Vec::new();
        let mut read = |_: &TextureInfo, pick: model::MipPick| -> Result<Vec<u8>, String> {
            asked.push(pick);
            Err("not read".into())
        };
        let drawn = material(0, &plain_slot(), &[], Some(&texture), &mut read, &mut notes);
        assert!(drawn.texture.is_none());
        assert!(asked.is_empty(), "no level is read: {asked:?}");
        assert_eq!(notes.len(), 1, "{notes:?}");
        let note = &notes[0];
        for part in ["synthetic_albedo_map_0", "512 px", "drawn plain"] {
            assert!(note.contains(part), "{note}");
        }
    }

    #[test]
    fn grey_cards_are_coloured_by_their_vertices_coloured_ones_are_not() {
        let tex = |rgba: [u8; 4]| raster::Texture { width: 2, height: 2, rgba: rgba.repeat(4) };
        assert!(greyscale(&tex([200, 200, 196, 255])));
        assert!(!greyscale(&tex([200, 120, 90, 255])));
        // Clear texels do not count; a texture with none visible is not one to colour.
        let mut holes = tex([200, 120, 90, 0]);
        holes.rgba[..4].copy_from_slice(&[90, 90, 90, 255]);
        assert!(greyscale(&holes));
        assert!(!greyscale(&tex([200, 200, 200, 0])));
    }

    #[test]
    fn the_pack_style_keeps_vertex_colours_only_on_grey_alpha_tested_cards() {
        let tex = |rgba: [u8; 4]| Some(raster::Texture { width: 2, height: 2, rgba: rgba.repeat(4) });
        let materials = [
            raster::Material { texture: tex([128, 128, 128, 255]), alpha_cut: true, double_sided: true }, // a fur card
            raster::Material { texture: tex([128, 128, 128, 255]), alpha_cut: false, double_sided: false }, // grey cloth
            raster::Material { texture: tex([150, 90, 60, 255]), alpha_cut: true, double_sided: true }, // coloured leaves
            raster::Material { texture: None, alpha_cut: true, double_sided: false }, // drawn plain
        ];
        // A robe's mask colour (3, 3, 3) on each, and on a mesh naming no material.
        let mesh = |material| raster::Mesh { positions: vec![[0.0; 3]], colors: vec![[3.0 / 255.0; 3]], material, ..Default::default() };
        let mut meshes: Vec<raster::Mesh> = (0..5).map(mesh).collect();
        keep_card_colours(&mut meshes, &materials);
        let kept: Vec<bool> = meshes.iter().map(|m| !m.colors.is_empty()).collect();
        assert_eq!(kept, [true, false, false, false, false]);
    }

    #[test]
    fn a_one_range_albedo_is_read_and_decoded_at_256_px() {
        let texture = bc7_albedo(1024, 1398128, vec![(0, 1398128)]);
        let mut asked = Vec::new();
        let mut notes = Vec::new();
        // BC7 mode 6 blocks (the low byte's bit 6 names the mode)
        let mut read = |_: &TextureInfo, pick: model::MipPick| -> Result<Vec<u8>, String> {
            asked.push(pick);
            Ok((0..pick.len).map(|i| if i % 16 == 0 { 0x40 } else { 0 }).collect())
        };
        let drawn = material(1, &plain_slot(), &["AlphaTested".into()], Some(&texture), &mut read, &mut notes);
        assert_eq!(asked, [model::MipPick { level: 2, width: 256, height: 256, offset: 1310720, len: 65536 }]);
        let decoded = drawn.texture.expect("decoded");
        assert_eq!((decoded.width, decoded.height, decoded.rgba.len()), (256, 256, 256 * 256 * 4));
        assert!(drawn.alpha_cut && !drawn.double_sided);
        assert!(notes.is_empty(), "{notes:?}");
    }

    /// The game folder for the tests that read the real game (read-only), or None: they are skipped.
    fn game_dir() -> Option<std::path::PathBuf> {
        match std::env::var("EMF_PORTRAIT_GAME") {
            Ok(dir) if !dir.is_empty() => Some(dir.into()),
            _ => {
                eprintln!("EMF_PORTRAIT_GAME is not set: skipped");
                None
            }
        }
    }

    #[test]
    fn the_game_wolf_is_found_by_template_and_by_model() {
        let Some(game) = game_dir() else { return };
        let mut archive = Archive::open(&game, "enshrouded").unwrap();
        let by_template = archive.inputs(&Target::Template(WOLF_TEMPLATE.into()), Style::Emf).unwrap();
        let by_model = archive.inputs(&Target::Model(WOLF_MODEL.into()), Style::Emf).unwrap();
        assert_eq!(by_template, by_model);
        assert_eq!(by_model.model, WOLF_MODEL);
        assert_eq!(by_model.name, "char_enemy_wolf_01");
        assert_eq!(by_model.albedo.len(), 2);
        assert!(by_model.albedo.iter().all(Option::is_some), "{:?}", by_model.albedo);
        assert_eq!(by_model.records.len(), 16);
        let error = archive.inputs(&Target::Model("00000000-1111-2222-3333-444444444444".into()), Style::Emf).unwrap_err();
        assert!(error.contains("00000000-1111-2222-3333-444444444444"), "{error}");
        // A template's GUID is not a render model's.
        assert!(archive.inputs(&Target::Model(WOLF_TEMPLATE.into()), Style::Emf).is_err());
    }

    #[test]
    fn the_game_wolf_decodes_with_its_textures() {
        let Some(game) = game_dir() else { return };
        let mut archive = Archive::open(&game, "enshrouded").unwrap();
        let inputs = archive.inputs(&Target::Model(WOLF_MODEL.into()), Style::Emf).unwrap();
        let (model, notes) = archive.model(&inputs, Style::Emf).unwrap();
        assert!(notes.is_empty(), "{notes:?}");
        assert_eq!(model.meshes.iter().map(|m| m.positions.len()).collect::<Vec<_>>(), [4170, 6287]);
        assert_eq!(model.materials.len(), 2);
        for material in &model.materials {
            let texture = material.texture.as_ref().expect("an albedo");
            assert_eq!((texture.width, texture.height), (256, 256));
            assert_eq!(texture.rgba.len(), 256 * 256 * 4);
        }
        // The body is opaque and single-sided; the fur cards are alpha-tested and double-sided.
        assert!(!model.materials[0].alpha_cut && !model.materials[0].double_sided);
        assert!(model.materials[1].alpha_cut && model.materials[1].double_sided);
        let fur = model.materials[1].texture.as_ref().unwrap();
        let clear = fur.rgba.chunks(4).filter(|p| p[3] < 128).count();
        assert!(clear > 1000 && clear < 256 * 256 - 1000, "the fur texture has holes and strands: {clear} clear");
    }

    /// The blacksmith Oswald: the template that plays his idle animation.
    const BLACKSMITH_TEMPLATE: &str = "c313f0a8-ed2e-444e-8384-a540f6bbd98e";

    fn width(model: &raster::Model) -> f32 {
        let xs = model.meshes.iter().flat_map(|m| m.triangles.iter().flatten().map(|&i| m.positions[i as usize][0]));
        let (lo, hi) = xs.fold((f32::INFINITY, f32::NEG_INFINITY), |(lo, hi), x| (lo.min(x), hi.max(x)));
        hi - lo
    }

    #[test]
    fn the_game_blacksmith_is_drawn_in_his_idle_pose() {
        let Some(game) = game_dir() else { return };
        let mut archive = Archive::open(&game, "enshrouded").unwrap();
        let target = Target::Template(BLACKSMITH_TEMPLATE.into());
        let emf = archive.inputs(&target, Style::Emf).unwrap();
        assert_eq!(emf.pose, None);
        let (bind, _) = archive.model(&emf, Style::Emf).unwrap();
        let pack = archive.inputs(&target, Style::Pack).unwrap();
        let pose = pack.pose.clone().expect("a pose");
        assert!(pose.to_ascii_lowercase().contains("idle"), "{pose}");
        assert_ne!(emf.records, pack.records, "the pose's records are in the hash");
        let (posed, notes) = archive.model(&pack, Style::Pack).unwrap();
        assert!(!notes.iter().any(|n| n.contains("bind pose")), "{notes:?}");
        // In the bind pose his arms are out and the hammer stands beside him; in his idle he holds it.
        let (b, p) = (width(&bind), width(&posed));
        assert!(p < 0.8 * b, "posed {p} m wide, bind {b} m");
    }

    /// Draws the game's wolf through the whole request path into EMF_PORTRAIT_OUT (or a folder in %TEMP%), outside
    /// the repository: game art never goes into it.
    #[test]
    fn the_game_wolf_is_drawn() {
        let Some(game) = game_dir() else { return };
        let out = std::env::var("EMF_PORTRAIT_OUT")
            .map(std::path::PathBuf::from)
            .unwrap_or_else(|_| std::env::temp_dir().join("emf_portraits_wolf"));
        let request = serde_json::json!({
            "game_dir": game.to_str().unwrap(), "cache_dir": out.to_str().unwrap(),
            "items": [{"key": "wolf", "template": WOLF_TEMPLATE, "frames": 24, "size": 256}]
        });
        let request: Request = serde_json::from_value(request).unwrap();
        let started = std::time::Instant::now();
        let reply = run(request, "enshrouded", Archive::open);
        eprintln!("{} in {} ms", reply.to_json(), started.elapsed().as_millis());
        assert_eq!(reply.code, crate::OK, "{}", reply.to_json());
        assert!(matches!(reply.items[0].status, Status::Drawn | Status::Current));
        for i in 0..24 {
            let path = out.join("wolf").join(format!("{i:02}.png"));
            let decoder = png::Decoder::new(std::io::BufReader::new(std::fs::File::open(&path).unwrap()));
            let mut reader = decoder.read_info().unwrap();
            let mut pixels = vec![0u8; reader.output_buffer_size()];
            reader.next_frame(&mut pixels).unwrap();
            let covered = pixels.chunks(4).filter(|p| p[3] > 0).count() as f32 / (256.0 * 256.0);
            assert!(covered > 0.04 && covered < 0.7, "frame {i}: {covered} covered");
            for corner in [0usize, 255, 255 * 256, 256 * 256 - 1] {
                assert_eq!(pixels[corner * 4 + 3], 0, "frame {i}: a clear corner");
            }
        }
    }
}

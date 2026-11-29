//! Save-editor display names from the installed game, never bundled game text. Sections: items (by item number),
//! skills (skill node id), knowledge (recipe id) and creatures (by template name: the names a creature template's own
//! data gives it, a boss's health bar and a villager's name; Kiln's asset API serves them per language, the `names`
//! kind).
use super::decode::{Decoder, Offsets, blob_array_at, blob_string_at, guid_bytes_at, guid_value, scalar, u32_at};
use super::extract::{Src, read_loca_all};
use crate::Result;
use crate::gameart::kfc::fnv1a32;
use crate::gameart::map::markers::clean;
use serde::Serialize;
use std::collections::BTreeMap;
use std::path::Path;

type Tables = BTreeMap<String, BTreeMap<u32, String>>;
/// section -> entry id (an item number as text, a template name) -> its loca tags, the first with a text wins
type Tags = BTreeMap<String, BTreeMap<String, Vec<u32>>>;

#[derive(Debug, Serialize)]
pub(crate) struct Names {
    format: u32,
    languages: BTreeMap<String, BTreeMap<String, BTreeMap<String, String>>>,
}

impl Names {
    pub(crate) fn language_count(&self) -> u64 {
        self.languages.len() as u64
    }
}

fn names_from_tags(tables: &Tables, tags: &Tags) -> Names {
    let english = tables.get("en-us");
    let languages = tables
        .iter()
        .map(|(code, table)| {
            let sections = tags
                .iter()
                .map(|(kind, entries)| {
                    let names = entries
                        .iter()
                        .filter_map(|(id, candidates)| {
                            let read = |t: &BTreeMap<u32, String>| {
                                candidates
                                    .iter()
                                    .filter(|tag| **tag != 0)
                                    .filter_map(|tag| t.get(tag))
                                    .map(|text| clean(text))
                                    .find(|text| !text.trim().is_empty())
                            };
                            read(table).or_else(|| english.and_then(read)).map(|name| (id.clone(), name))
                        })
                        .collect();
                    (kind.clone(), names)
                })
                .collect();
            (code.clone(), sections)
        })
        .collect();
    Names { format: 1, languages }
}

/// The same ids as items.json, skills.nodes and conhecimento.json: itemId, skill node id and recipeId.
/// Knowledge flags without a player-facing name have no loca tag and deliberately keep the editor's old label.
pub(crate) fn extract(game_dir: &Path) -> Result<Names> {
    let s = Src::open(game_dir)?;
    let tables = read_loca_all(&s)?;
    let o = Offsets::new(&s.types);
    let mut items = BTreeMap::new();
    let mut item_guids = BTreeMap::new();
    let id_off = o.need("keen::ItemInfo", "itemId")?;
    let name_off = o.need("keen::ItemInfo", "name")?;
    for (ix, key) in s.of_type("keen::ItemInfo")? {
        if key.part != 0 {
            continue;
        }
        let b = s.kfc.read(ix)?;
        if let (Some(id), Some(guid)) = (u32_at(&b, id_off), guid_bytes_at(&b, name_off)) {
            let tag = fnv1a32(&guid);
            items.insert(id, vec![tag]);
            item_guids.insert(key.guid_text(), vec![tag]);
        }
    }
    let dec = Decoder::new(&s.types);
    let tree = dec.decode("keen::SkillTreeResource", &s.one("keen::SkillTreeResource")?, 0)?;
    let skills =
        tree["nodes"].as_array().into_iter().flatten().filter_map(|node| Some((scalar(&node["id"])? as u32, vec![scalar(&node["name"])? as u32]))).collect();
    let mut knowledge = items.clone();
    let recipes = dec.decode("keen::RecipeRegistryResource", &s.one("keen::RecipeRegistryResource")?, 0)?;
    for recipe in recipes["recipes"].as_array().into_iter().flatten() {
        let Some(id) = scalar(&recipe["recipeId"]) else { continue };
        let mut tags = Vec::new();
        if let Some(guid) = guid_value(&recipe["recipeName"]).and_then(|g| crate::gameart::modded::guid_bytes(&g)) {
            tags.push(fnv1a32(&guid));
        }
        // Unnamed recipes display the produced item's name, just as the existing editor tables do.
        if let Some(output) = recipe["output"].as_array().and_then(|a| a.first()) {
            let output_tags =
                scalar(&output["item"]).and_then(|id| items.get(&(id as u32))).or_else(|| output["itemRef"].as_str().and_then(|guid| item_guids.get(guid)));
            if let Some(output_tags) = output_tags {
                tags.extend(output_tags);
            }
        }
        knowledge.insert(id as u32, tags);
    }
    // a game whose templates cannot be read still gives the other sections
    let creatures = creature_names(&s, &o).unwrap_or_default();
    let keyed = |m: BTreeMap<u32, Vec<u32>>| m.into_iter().map(|(k, v)| (k.to_string(), v)).collect::<BTreeMap<_, _>>();
    Ok(names_from_tags(
        &tables,
        &BTreeMap::from([
            ("items".into(), keyed(items)),
            ("skills".into(), keyed(skills)),
            ("knowledge".into(), keyed(knowledge)),
            ("creatures".into(), creatures),
        ]),
    ))
}

/// Where a creature template's names are: `TemplateResource.name` and `.components` (a blob array of
/// `BlobVariant<Component>`: a type hash and a body offset), per component type the hash and the offset of its
/// `LocaTagReference` name field, in the order they win, and the components that make a template a creature (its AI
/// program: enemy, wildlife, animal, villager), so a map label's `LocaTagComponent` is no creature name.
struct CreatureNameLayout {
    name: usize,
    components: usize,
    variant: usize,
    fields: Vec<(u32, usize)>,
    creature: Vec<u32>,
}

/// A creature template's name and the loca tags of its own names (in `fields` order), or None for a template that is
/// no creature or has no name. The game names a creature in its data only for a boss (`BossHealthBar.displayName`, the
/// bar's title) and a villager (`LocaTagComponent.locaTag`, `NpcSetup.name`); other creatures' `HealthBar` has none.
fn creature_name_tags(b: &[u8], l: &CreatureNameLayout) -> Option<(String, Vec<u32>)> {
    let name = blob_string_at(b, l.name);
    if name.is_empty() {
        return None;
    }
    let (base, n) = blob_array_at(b, l.components)?;
    let mut found: Vec<(usize, u32)> = Vec::new();
    let mut creature = l.creature.is_empty();
    for i in 0..n.min(512) {
        let at = base + l.variant * i;
        let (Some(h), Some(rel)) = (u32_at(b, at), u32_at(b, at + 4)) else { break };
        creature |= l.creature.contains(&h);
        let Ok(body) = usize::try_from(at as i64 + 4 + rel as i32 as i64) else { continue };
        for (rank, (hash, off)) in l.fields.iter().enumerate() {
            if h == *hash
                && let Some(g) = guid_bytes_at(b, body + off)
            {
                found.push((rank, fnv1a32(&g)));
            }
        }
    }
    found.sort_by_key(|(rank, _)| *rank);
    (creature && !found.is_empty()).then(|| (name, found.into_iter().map(|(_, t)| t).collect()))
}

/// Every creature template that names itself, by template name (what creature_catalog's `name` is).
fn creature_names(s: &Src, o: &Offsets) -> Result<BTreeMap<String, Vec<u32>>> {
    const T: &str = "keen::ecs::TemplateResource";
    let variant = s
        .types
        .get("keen::BlobVariant<keen::ecs::Component>")
        .map(|t| t.size as usize)
        .filter(|n| *n > 0)
        .ok_or_else(|| crate::Error::new(crate::ErrorCode::Unsupported, "no BlobVariant<Component> in this game's reflection"))?;
    let fields = [("keen::ecs::BossHealthBar", "displayName"), ("keen::ecs::LocaTagComponent", "locaTag"), ("keen::ecs::NpcSetup", "name")]
        .iter()
        .filter_map(|(t, f)| Some((s.types.get(t)?.hash, o.get(t, f)?)))
        .collect();
    // the AI programs native/services/creatures/gen_catalog.py sorts creatures by (Kiln.Creatures' kinds)
    let creature: Vec<u32> = ["keen::ecs::Enemy01BehaviorState", "keen::ecs::Wildlife", "keen::ecs::Animal", "keen::ecs::ActiveNpcState"]
        .iter()
        .filter_map(|t| Some(s.types.get(t)?.hash))
        .collect();
    if creature.is_empty() {
        return Err(crate::Error::new(crate::ErrorCode::Unsupported, "no creature components in this game's reflection"));
    }
    let l = CreatureNameLayout { name: o.need(T, "name")?, components: o.need(T, "components")?, variant, fields, creature };
    let mut out = BTreeMap::new();
    for (ix, key) in s.of_type(T)? {
        if key.part != 0 {
            continue;
        }
        if let Some((name, tags)) = creature_name_tags(&s.kfc.read(ix)?, &l) {
            out.insert(name, tags);
        }
    }
    Ok(out)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::gameart::map::markers::loca_table;

    fn fixture(entries: &[(u32, &str)]) -> Vec<u8> {
        let mut b = vec![0u8; 8 + entries.len() * 24];
        b[..4].copy_from_slice(&8i32.to_le_bytes());
        b[4..8].copy_from_slice(&(entries.len() as u32).to_le_bytes());
        for (i, (id, text)) in entries.iter().enumerate() {
            let o = 8 + i * 24;
            b[o..o + 4].copy_from_slice(&id.to_le_bytes());
            let at = b.len();
            b[o + 4..o + 8].copy_from_slice(&((at - o - 4) as i32).to_le_bytes());
            b[o + 8..o + 12].copy_from_slice(&(text.len() as u32).to_le_bytes());
            b.extend_from_slice(text.as_bytes());
        }
        b
    }

    fn tags() -> Tags {
        BTreeMap::from([
            ("items".into(), BTreeMap::from([("123".into(), vec![7])])),
            ("skills".into(), BTreeMap::from([("456".into(), vec![42])])),
            ("knowledge".into(), BTreeMap::from([("789".into(), vec![99, 7])])),
            ("creatures".into(), BTreeMap::from([("Enemy_Boss_Test_Golem".into(), vec![42, 7])])),
        ])
    }

    #[test]
    fn editor_names_extract_every_language_and_decimal_editor_ids() {
        // Synthetic loca content, parsed with the same reader as the installed game's tables.
        let codes = ["en-us", "de-de", "fr-fr", "it-it", "es-es", "ru-ru", "pl-pl", "ja-jp", "ko-kr", "pt-br", "zh-cn", "zh-tw", "th-th", "tr-tr", "uk-ua"];
        let tables = codes
            .iter()
            .map(|code| {
                let text = format!("<b>Test {code}</b>");
                ((*code).into(), loca_table(&fixture(&[(7, &text), (42, "Test skill")]), 0, 4, 24).unwrap())
            })
            .collect();
        let names = names_from_tags(&tables, &tags());
        assert_eq!(names.languages.len(), codes.len());
        for code in codes {
            assert_eq!(names.languages[code]["items"]["123"], format!("Test {code}"));
            assert_eq!(names.languages[code]["skills"]["456"], "Test skill");
            assert_eq!(names.languages[code]["knowledge"]["789"], format!("Test {code}"));
            assert_eq!(names.languages[code]["creatures"]["Enemy_Boss_Test_Golem"], "Test skill");
        }
        let v = serde_json::to_value(names).unwrap();
        assert_eq!(v["languages"]["zh-cn"]["items"]["123"], "Test zh-cn");
        assert_eq!(v["languages"]["de-de"]["creatures"]["Enemy_Boss_Test_Golem"], "Test skill");
    }

    #[test]
    fn editor_names_missing_tag_uses_english_then_omits_unknowns() {
        let tables = BTreeMap::from([
            ("en-us".into(), loca_table(&fixture(&[(7, "English item"), (42, "English skill")]), 0, 4, 24).unwrap()),
            ("zh-cn".into(), loca_table(&fixture(&[(7, "测试物品"), (42, "<b></b>")]), 0, 4, 24).unwrap()),
        ]);
        let mut tags = tags();
        tags.get_mut("items").unwrap().insert("999".into(), vec![1000]);
        let names = names_from_tags(&tables, &tags);
        assert_eq!(names.languages["zh-cn"]["skills"]["456"], "English skill");
        assert_eq!(names.languages["zh-cn"]["knowledge"]["789"], "测试物品");
        assert!(!names.languages["zh-cn"]["items"].contains_key("999"));
    }

    #[test]
    fn editor_names_missing_english_does_not_use_an_unrelated_language() {
        let tables = BTreeMap::from([("de-de".into(), BTreeMap::from([(7, "Test".into())]))]);
        let names = names_from_tags(&tables, &tags());
        assert_eq!(names.languages["de-de"]["items"]["123"], "Test");
        assert!(names.languages["de-de"]["skills"].is_empty());
    }

    /// A TemplateResource-shaped blob: the name, then a components array of (type hash, body offset) variants whose
    /// bodies hold a GUID (a LocaTagReference) at the field's offset.
    fn template(name: &str, comps: &[(u32, [u8; 16])]) -> Vec<u8> {
        // name: BlobString at 0 (offset from 0, length); components: BlobArray at 8; variants of 8 bytes from 16;
        // bodies of 20 bytes (4 bytes before the GUID: the field's offset is 4) after them; the name text last
        let vars = 16;
        let bodies = vars + 8 * comps.len();
        let text = bodies + 20 * comps.len();
        let mut b = vec![0u8; text + name.len()];
        b[0..4].copy_from_slice(&(text as i32).to_le_bytes());
        b[4..8].copy_from_slice(&(name.len() as u32).to_le_bytes());
        b[8..12].copy_from_slice(&((vars - 8) as i32).to_le_bytes());
        b[12..16].copy_from_slice(&(comps.len() as u32).to_le_bytes());
        for (i, (hash, guid)) in comps.iter().enumerate() {
            let at = vars + 8 * i;
            let body = bodies + 20 * i;
            b[at..at + 4].copy_from_slice(&hash.to_le_bytes());
            b[at + 4..at + 8].copy_from_slice(&((body - at - 4) as i32).to_le_bytes());
            b[body + 4..body + 20].copy_from_slice(guid);
        }
        b[text..].copy_from_slice(name.as_bytes());
        b
    }

    #[test]
    fn creature_names_of_creatures_only_a_bosss_health_bar_first_none_without() {
        const BOSS_BAR: u32 = 0x1111;
        const NPC: u32 = 0x2222;
        const HEALTH_BAR: u32 = 0x5857011E;
        const ENEMY_AI: u32 = 0x3333;
        const VILLAGER: u32 = 0x4444;
        let l = CreatureNameLayout { name: 0, components: 8, variant: 8, fields: vec![(BOSS_BAR, 4), (NPC, 4)], creature: vec![ENEMY_AI, VILLAGER] };
        let (g1, g2) = ([1u8; 16], [2u8; 16]);
        let (name, tags) = creature_name_tags(&template("Enemy_Boss_Test_Golem", &[(ENEMY_AI, [0u8; 16]), (HEALTH_BAR, [9u8; 16]), (NPC, g2), (BOSS_BAR, g1)]), &l).unwrap();
        assert_eq!(name, "Enemy_Boss_Test_Golem");
        assert_eq!(tags, vec![fnv1a32(&g1), fnv1a32(&g2)]);
        // an ordinary enemy: a health bar has no name
        assert!(creature_name_tags(&template("Enemy_Fogger_Ranger", &[(ENEMY_AI, [0u8; 16]), (HEALTH_BAR, [9u8; 16])]), &l).is_none());
        // a name on something that is no creature (a map label's loca tag)
        assert!(creature_name_tags(&template("8kMapLabel_Test", &[(NPC, g2)]), &l).is_none());
        assert_eq!(creature_name_tags(&template("NPC_Test_Smith", &[(VILLAGER, [0u8; 16]), (NPC, g2)]), &l).unwrap().1, vec![fnv1a32(&g2)]);
        // a null name reference is no name; a template without a name is skipped
        assert!(creature_name_tags(&template("NPC_Empty", &[(VILLAGER, [0u8; 16]), (NPC, [0u8; 16])]), &l).is_none());
        assert!(creature_name_tags(&template("", &[(VILLAGER, [0u8; 16]), (NPC, g2)]), &l).is_none());
        // a cut-off blob never reads past its end
        let mut short = template("NPC_Cut", &[(NPC, g2)]);
        short.truncate(20);
        assert!(creature_name_tags(&short, &l).is_none());
    }
}

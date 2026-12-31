// LevelManifest: offline, read-only. One level's COMMANDS.PAK -> the per-level facts AIMP pins today
// as TECH_COMMS compile-time catalogs (doors, pickups, hack stations, hiding paths, characters by
// species with their script pair, Alien candidates, level switches, checkpoints, display models).
// Paths use the same convention as src/game/entity_path.h: root 4AF05BFE (InstanceGuid) followed by
// the full ordered chain of function-entity IDs from EntryPoints[0].
//
// Row order: doors follow the authored (functions_dictionary) walk of tools/door-manifest, which is the
// order of the original hand-pinned door_catalog.h; every other table follows the ID-sorted walk
// (lexicographic path order), which is the order of the other pinned catalogs.
// Characters carry `pose`: the composed world transform at full float precision (x, y, z, yaw radians).
// Schema 3 adds:
// - characters[].alien: for a Character inside a Xenomorph_NPC, that instance's holder and ancestor
//   composites, explicit parameters and every authored link (holder, aliases, proxies, and what a
//   TriggerBindCharacter binds it to). emit_cpp.py scores these to choose the level's Alien.
// - static pickups by the runtime census shape (AddToInventory E2835CFB beside InventoryItem F7A88FF5),
//   with item/quantity/position, cross-checked against an independent instance count (GCIP too);
//   otherPickupSources lists AddToInventory outside that shape (debug/DLC loadouts, weapon stands).
// - hackStations: hack mechanisms that are not door packages (Wall_Control_Package, Strongbox), with
//   their package, Door_Mechanism side, difficulty and authored output links.
//
// Schema 4 adds:
// - traversals: every reachable instance of the traversal archetypes the copy replays
//   (src/game/full_player_traversal.cpp): ladder_scalable, Traversal_OneShot_OnSpline (mantle) and
//   Door_floor_vent_logic, with the definition's GUID; traversalOther counts other Archetypes\Traversal\
//   composites (no replay yet). The fingerprints carry those definitions and their pinned leaf ids.
// - identityCandidates: every composite definition holding a Character whose character_type is
//   THE_PLAYER (the copy's private identity, src/game/full_player_identity.cpp), with its node types.
// - --entities <out.jsonl>: the whole COMMANDS.PAK as tools/script-surface records (one entity per line,
//   after a {"meta":...} line naming the level, archive digest and root composite), the input of
//   tools/trigger-manifest/generate.py for the level.
// - --tracks <out.json>: the CAGEAnimations that have the player on one of their character tracks (no entity record shows a track):
//   composite and entity id, and the VariableThePlayer the track names. run_all.ps1 joins them to tools/trigger-manifest/scene_tracks.json.
//
// usage: LevelManifest <COMMANDS.PAK> <output.json> [level-name] [--entities <out.jsonl>] [--tracks <out.json>]
using CATHODE;
using CATHODE.Scripting;
using CATHODE.Scripting.Internal;
using System.Numerics;
using System.Security.Cryptography;
using System.Text.Json;

string? entitiesOut = null, tracksOut = null;
{
    var rest = new List<string>();
    for (int i = 0; i < args.Length; i++) {
        if (args[i] == "--entities" && i + 1 < args.Length) { entitiesOut = Path.GetFullPath(args[++i]); continue; }
        if (args[i] == "--tracks" && i + 1 < args.Length) { tracksOut = Path.GetFullPath(args[++i]); continue; }
        rest.Add(args[i]);
    }
    args = rest.ToArray();
}
if (args.Length < 2) { Console.Error.WriteLine("LevelManifest <COMMANDS.PAK> <output.json> [level-name] [--entities <out.jsonl>] [--tracks <out.json>]"); return 2; }
var source = Path.GetFullPath(args[0]);
var output = Path.GetFullPath(args[1]);
var levelName = args.Length >= 3 ? args[2] : new DirectoryInfo(Path.GetDirectoryName(source)!).Parent!.Name;
var gameDir = Path.GetFullPath(Path.Combine(Path.GetDirectoryName(source)!, "..", "..", "..", "..", ".."));
foreach (var o in new[] { output, entitiesOut, tracksOut })
    if (o != null && o.StartsWith(gameDir + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase))
        throw new ArgumentException("Output must be outside the game directory.");

var bytes = File.ReadAllBytes(source);
var sha256 = Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant();
var diagnostics = new StringWriter(); var original = Console.Out; Console.SetOut(diagnostics);
Commands commands;
try { commands = new Commands(source, null!, null!, null!); } finally { Console.SetOut(original); }
if (!commands.Loaded || commands.EntryPoints[0] == null) { Console.Error.WriteLine("COMMANDS.PAK did not load"); return 1; }

const uint Root = 1257266174u;          // 0x4AF05BFE, CathodeLib ShortGuid.InstanceGuid (entity_path.h)
const uint DoorFn = 2942650811u;        // FunctionType.Door
uint T(FunctionType t) => (uint)t;
string Hex(uint v) => v.ToString("X8");
var composites = commands.Entries.ToDictionary(c => c.shortGUID.AsUInt32);

// ---- collected rows
var doors = new List<object>(); var pickups = new List<object>(); var otherSpawners = new List<object>();
var tools = new List<object>(); var otherMechanisms = new Dictionary<string, int>();
var hiding = new List<object>(); var characters = new List<object>(); var switches = new List<object>();
var checkpoints = new List<object>(); var debugCheckpoints = new List<object>(); var levelInfos = new List<object>(); var activeMission = new List<object>();
var missions = new SortedDictionary<string, int>(); var counts = new SortedDictionary<string, int>();
var issues = new List<object>();
var hackStations = new List<object>(); var otherPickupSources = new List<object>();
var traversals = new List<object>(); var traversalOther = new SortedDictionary<string, int>();
// The traversal archetypes the copy replays (full_player_traversal.cpp), by definition name suffix.
string? TraversalKind(string name) =>
    name.EndsWith("\\Traversal\\ladder_scalable", StringComparison.OrdinalIgnoreCase) ? "ladder" :
    name.EndsWith("\\Traversal\\Traversal_OneShot_OnSpline", StringComparison.OrdinalIgnoreCase) ? "mantle" :
    name.EndsWith("\\Door_floor_vent_logic", StringComparison.OrdinalIgnoreCase) ? "floorVent" : null;
const uint StaticAdd = 0xE2835CFBu, StaticItem = 0xF7A88FF5u; // pickup_common AddToInventory + InventoryItem (pickup_native.cpp)
const uint GcipWorldPickup = 0x758A8A77u;                       // Archetypes\Gameplay\GCIP_WorldPickup (native type, pickup_native.cpp)
int visits = 0;
var active = new HashSet<uint>();

void Count(string key) => counts[key] = counts.GetValueOrDefault(key) + 1;
string? Str(Parameter? p) => p?.content is cString s ? s.value : null;
object? Val(ParameterData? c) => c switch {
    cString s => s.value, cInteger i => i.value, cBool b => b.value, cFloat f => f.value,
    cEnum e => new { e = e.enumID.ToString(), i = e.enumIndex },
    cTransform t => new { pos = new[] { t.position.X, t.position.Y, t.position.Z }, rot = new[] { t.rotation.X, t.rotation.Y, t.rotation.Z } },
    cVector3 v => new[] { v.value.X, v.value.Y, v.value.Z }, _ => c?.dataType.ToString() };
Parameter? P(Entity e, string name) => e.parameters.FirstOrDefault(p => p.name.ToString() == name);
object Params(Entity e) => e.parameters.ToDictionary(p => p.name.ToString(), p => Val(p.content));
uint[] Arr(List<uint> p) => p.ToArray();
uint Pair(List<uint> path) {
    // Composite instance ID of the composite that holds the leaf: CathodeLib GenerateCompositeInstanceID
    // over the chain without the root marker (its own InstanceGuid seed) and without the leaf.
    var chain = path.Skip(1).Select(x => new ShortGuid(x)).ToList();
    return chain.GenerateCompositeInstanceID(true).AsUInt32;
}
// World transform: compose every ancestor instance's explicit "position" (child first, row vectors),
// rotation as CathodeLib Euler degrees (X pitch, Y yaw, Z roll). Linked/variable positions are not
// resolved (reported as composed from explicit values only).
const float Deg = MathF.PI / 180f;
Matrix4x4 Local(Entity e) => P(e, "position")?.content is cTransform t
    ? Matrix4x4.CreateFromYawPitchRoll(t.rotation.Y * Deg, t.rotation.X * Deg, t.rotation.Z * Deg) * Matrix4x4.CreateTranslation(t.position)
    : Matrix4x4.Identity;
float[]? Position(List<FunctionEntity> stack, Entity? self = null) {
    var m = self == null ? Matrix4x4.Identity : Local(self);
    for (int i = stack.Count - 1; i >= 0; i--) m *= Local(stack[i]);
    var forward = Vector3.TransformNormal(Vector3.UnitZ, m);
    var yaw = MathF.Atan2(forward.X, forward.Z) / Deg;
    return new[] { MathF.Round(m.M41, 3), MathF.Round(m.M42, 3), MathF.Round(m.M43, 3), MathF.Round(yaw, 1) };
}
var compStack = new List<Composite>();
string Species(Composite holder, FunctionEntity ch, List<FunctionEntity> stack) {
    var cls = P(ch, "character_class")?.content as cEnum;
    for (int i = stack.Count - 1; cls == null && i >= 0; i--) cls = P(stack[i], "character_class")?.content as cEnum;
    if (cls != null && cls.enumIndex >= 0 && cls.enumIndex <= 9) return ((CHARACTER_CLASS_NAMES)cls.enumIndex).ToString();
    // Nearest archetype ancestor (NPC_Logic is shared by every species).
    for (int i = compStack.Count - 1; i >= 0; i--) {
        var n = compStack[i].name.ToUpperInvariant();
        if (n.EndsWith("\\NPC_LOGIC")) continue;
        if (n.Contains("XENOMORPH") || n.EndsWith("\\ALIEN_NPC")) return "ALIEN";
        if (n.Contains("FACEHUGGER")) return "FACEHUGGER";
        if (n.Contains("ANDROID_HEAVY")) return "ANDROID_HEAVY";
        if (n.Contains("ANDROID")) return "ANDROID";
        if (n.Contains("SPAWNPOSITIONSELECT")) return "PLAYER_SPAWN";
        if (n.Contains("CUTSCENE_ACTORS") || n.Contains("\\ACTORS\\")) return "ACTOR";
        if (n.Contains("\\NPCS\\HUMAN") || n.Contains("SECURITY") || n.Contains("CIVILIAN")) return "HUMAN";
        if (n.Contains("\\NPCS\\")) return "NPC_OTHER";
    }
    return "unknown";
}
string Archetype() {
    for (int i = compStack.Count - 1; i >= 0; i--) if (!compStack[i].name.EndsWith("\\NPC_Logic", StringComparison.OrdinalIgnoreCase)) return compStack[i].name;
    return "";
}
float[] Pose(List<FunctionEntity> stack, Entity self) {
    var m = Local(self);
    for (int i = stack.Count - 1; i >= 0; i--) m *= Local(stack[i]);
    var forward = Vector3.TransformNormal(Vector3.UnitZ, m);
    return new[] { m.M41, m.M42, m.M43, MathF.Atan2(forward.X, forward.Z) };
}
// ---- authored links around one function-entity instance (Alien choice, hack-station outputs)
// Alias and proxy entities name an instance by a chain of function-entity IDs: an alias relative to the
// composite that holds it, a proxy from the level root. A reference matches only the instance's own
// chain (never another instance of the same shared definition).
var referencesByComposite = commands.Entries.ToDictionary(c => c.shortGUID.AsUInt32, c => c.GetEntities()
    .Select(e => (entity: e, path: e is AliasEntity a ? a.alias.path : e is ProxyEntity x ? x.proxy.path : null))
    .Where(r => r.path != null).Select(r => (r.entity, path: r.path!.Select(g => g.AsUInt32).Where(v => v != 0).ToArray()))
    .Where(r => r.path.Length > 0).ToList());
// A link endpoint's type: the function type, the full composite name of a composite instance, or the
// entity variant (ALIAS, PROXY, VARIABLE).
string TypeName(Entity e) => e is FunctionEntity f
    ? (composites.TryGetValue(f.function.AsUInt32, out var ch) ? ch.name : ((FunctionType)f.function.AsUInt32).ToString())
    : e.variant.ToString();
// Links of `self` inside composite `c`: inbound (sibling -> self) and outbound (self -> sibling). A
// TriggerBindCharacter that binds `self` (characters -> self) also contributes what it binds it to.
// `basePath` is the instance path of `c` (null when unknown): an outbound link to a plain function
// entity then carries that entity's full path.
List<object> Links(Composite c, Entity self, string where, IEnumerable<uint>? basePath) {
    var rows = new List<object>();
    foreach (var l in self.childLinks) {
        var t = c.GetEntityByID(l.linkedEntityID);
        rows.Add(new { dir = "out", where, pin = l.thisParamID.ToString(), type = t == null ? "?" : TypeName(t),
                       name = t == null ? Hex(l.linkedEntityID.AsUInt32) : commands.Utils.GetEntityName(c, t), targetPin = l.linkedParamID.ToString(),
                       target = t is FunctionEntity && basePath != null ? basePath.Append(l.linkedEntityID.AsUInt32).ToArray() : null });
    }
    foreach (var s in c.GetEntities()) foreach (var l in s.childLinks) {
        if (l.linkedEntityID != self.shortGUID) continue;
        var type = TypeName(s);
        rows.Add(new { dir = "in", where, pin = l.thisParamID.ToString(), type, name = commands.Utils.GetEntityName(c, s), targetPin = l.linkedParamID.ToString(), target = (uint[]?)null });
        if (type == "TriggerBindCharacter") foreach (var b in s.childLinks) {
            if (b.linkedEntityID == self.shortGUID) continue;
            var t = c.GetEntityByID(b.linkedEntityID);
            rows.Add(new { dir = "bind", where, pin = b.thisParamID.ToString(), type = t == null ? "?" : TypeName(t),
                           name = t == null ? Hex(b.linkedEntityID.AsUInt32) : commands.Utils.GetEntityName(c, t), targetPin = b.linkedParamID.ToString(), target = (uint[]?)null });
        }
    }
    return rows;
}
// Every link of the instance stack[at] (held by compStack[at]): its holder's, plus those of every alias
// (a chain relative to the ancestor composite that holds it) or proxy (the root composite's ID, then the
// chain from the root) that names exactly this instance.
List<object> InstanceLinks(List<FunctionEntity> stack, int at) {
    // The instance path of compStack[j] is the root marker plus stack[0..j-1].
    IEnumerable<uint> Base(int j) => stack.Take(j).Select(f => f.shortGUID.AsUInt32).Prepend(Root);
    var rows = Links(compStack[at], stack[at], "holder", Base(at));
    for (int j = 0; j <= at; j++) {
        var rel = stack.Skip(j).Take(at - j + 1).Select(f => f.shortGUID.AsUInt32).ToArray();
        foreach (var (entity, path) in referencesByComposite[compStack[j].shortGUID.AsUInt32])
            if (entity is AliasEntity && path.SequenceEqual(rel)) rows.AddRange(Links(compStack[j], entity, "alias:" + compStack[j].name, Base(j)));
    }
    // A proxy's path starts with the level's root composite, then the instance chain from it.
    var abs = stack.Take(at + 1).Select(f => f.shortGUID.AsUInt32).Prepend(commands.EntryPoints[0].shortGUID.AsUInt32).ToArray();
    foreach (var (cid, refs) in referencesByComposite) foreach (var (entity, path) in refs)
        if (entity is ProxyEntity && path.SequenceEqual(abs))
            rows.AddRange(Links(composites[cid], entity, "proxy:" + composites[cid].name, null));
    return rows;
}
// The Alien choice's facts (emit_cpp.py scores them): the Xenomorph_NPC instance that holds this
// Character, its holder and ancestor composites, its explicit parameters and every authored link.
object? AlienFacts(List<FunctionEntity> stack) {
    int at = -1;
    for (int i = stack.Count - 1; i >= 0 && at < 0; i--)
        if (composites.TryGetValue(stack[i].function.AsUInt32, out var c) && c.name.EndsWith("\\Xenomorph_NPC", StringComparison.OrdinalIgnoreCase)) at = i;
    if (at < 0) return null;
    return new { instance = commands.Utils.GetEntityName(compStack[at], stack[at]), holder = compStack[at].name,
                 composites = compStack.Take(at + 1).Select(c => c.name).ToArray(),
                 parameters = stack[at].parameters.Where(p => p.name.ToString() != "position").ToDictionary(p => p.name.ToString(), p => Val(p.content)),
                 links = InstanceLinks(stack, at) };
}
// A hack station that is not a door package: a Wall_Control_Package (Door_Mechanism_Front inside it, so
// the hacking nodes are the door ones under that side) or a prop that holds one (Strongbox). `stack`
// ends with the station instance itself. Outputs: every authored link of the station instance, plus
// the links of the Wall_Control_Package inside a prop (what the prop does when it is hacked).
object HackStation(Composite def, FunctionEntity station, List<uint> path, List<string> labels, string side, string mech, List<FunctionEntity> stack) {
    const string Wcp = "\\Wall_Control_Package";
    bool IsWcp(Composite c) => c.name.EndsWith(Wcp, StringComparison.OrdinalIgnoreCase);
    var kind = IsWcp(def) ? "WallControl" : def.name.EndsWith("\\Strongbox", StringComparison.OrdinalIgnoreCase) ? "Strongbox" : "Other";
    FunctionEntity? inner = IsWcp(def) ? null : def.functions_dictionary.Values.FirstOrDefault(f => composites.TryGetValue(f.function.AsUInt32, out var c) && IsWcp(c));
    var wcp = IsWcp(def) ? def : inner == null ? null : composites[inner.function.AsUInt32];
    var package = IsWcp(def) ? new List<uint>(path) : inner == null ? null : new List<uint>(path) { inner.shortGUID.AsUInt32 };
    var wanted = side.StartsWith("Front") ? "Door_Mechanism_Front" : "Door_Mechanism_Back";
    var sides = wcp?.functions_dictionary.Values.Where(f => commands.Utils.GetEntityName(wcp, f).Equals(wanted, StringComparison.OrdinalIgnoreCase)).Select(f => Hex(f.shortGUID.AsUInt32)).ToArray() ?? Array.Empty<string>();
    int? Int(Entity? e, params string[] names) { foreach (var n in names) if (e != null && P(e, n)?.content is cInteger i) return i.value; return null; }
    bool? Bool(Entity? e, params string[] names) { foreach (var n in names) if (e != null && P(e, n)?.content is cBool b) return b.value; return null; }
    var outputs = InstanceLinks(stack, stack.Count - 1);
    if (inner != null) outputs.AddRange(Links(def, inner, "inner:" + def.name, path));
    return new { kind, mechanism = mech, side, station = string.Join(" / ", labels.Skip(1)), stationPath = Arr(path), definition = def.name,
                 package = package == null ? null : Arr(package), sideCandidates = sides,
                 difficulty = Int(station, "HackingDifficulty", "hacking_difficulty") ?? Int(inner, "HackingDifficulty", "hacking_difficulty"),
                 poweredOnReset = Bool(station, "PoweredOnReset", "powered_on_reset") ?? Bool(inner, "PoweredOnReset", "powered_on_reset"),
                 lockedOnReset = Bool(station, "LockedOnReset", "lock_on_reset") ?? Bool(inner, "LockedOnReset", "lock_on_reset"),
                 mapKeyframe = Str(P(station, "map_keyframe")), position = Position(stack.Take(stack.Count - 1).ToList(), station), outputs };
}
Dictionary<string, string> AncestorStrings(List<FunctionEntity> stack) {
    var d = new Dictionary<string, string>();
    for (int i = stack.Count - 1; i >= 0; i--) foreach (var p in stack[i].parameters)
        if (p.content is cString s && !string.IsNullOrEmpty(s.value) && !d.ContainsKey(p.name.ToString())) d[p.name.ToString()] = s.value;
    return d;
}

void Walk(Composite comp, List<uint> path, List<string> labels, List<FunctionEntity> stack) {
    if (++visits > 2_000_000) throw new InvalidDataException("visit budget");
    if (path.Count > 64) { issues.Add(new { kind = "depth", path = labels }); return; }
    if (!active.Add(comp.shortGUID.AsUInt32)) { issues.Add(new { kind = "cycle", composite = comp.name }); return; }
    compStack.Add(comp);
    var cname = comp.name;
    if (cname.StartsWith("SCRIPT_StoryMission\\", StringComparison.OrdinalIgnoreCase)) {
        var seg = cname.Split('\\')[1]; missions[seg] = missions.GetValueOrDefault(seg) + 1;
    }
    if (cname.EndsWith("\\Hiding_logic_common", StringComparison.OrdinalIgnoreCase)) {
        foreach (var leafName in new[] { "LowMoFo", "High" }) {
            var leaf = comp.functions_dictionary.Values.FirstOrDefault(f => commands.Utils.GetEntityName(comp, f) == leafName);
            if (leaf == null) { issues.Add(new { kind = "hiding_leaf_missing", leafName, path = labels }); continue; }
            var p = new List<uint>(path) { leaf.shortGUID.AsUInt32 };
            hiding.Add(new { path = Arr(p), labels = string.Join(" / ", labels.Skip(1).Append(leafName)), definition = Hex(comp.shortGUID.AsUInt32), position = Position(stack) });
        }
    }
    foreach (var fn in comp.functions_dictionary.Values.OrderBy(f => f.shortGUID.AsUInt32)) {
        var fid = fn.function.AsUInt32;
        var next = new List<uint>(path) { fn.shortGUID.AsUInt32 };
        var name = commands.Utils.GetEntityName(comp, fn);
        var nextLabels = new List<string>(labels) { name };
        if (composites.TryGetValue(fid, out var child)) {
            var tkind = TraversalKind(child.name);
            if (tkind != null)
                traversals.Add(new { kind = tkind, composite = Hex(child.shortGUID.AsUInt32), definition = child.name, path = Arr(next),
                                     labels = string.Join(" / ", nextLabels.Skip(1)), position = Position(stack, fn) });
            else if (child.name.Contains("\\Traversal\\", StringComparison.OrdinalIgnoreCase))
                traversalOther[child.name] = traversalOther.GetValueOrDefault(child.name) + 1;
            foreach (var side in new[] { "FrontMechanism", "RearMechanism" }) {
                if (P(fn, side)?.content is not cEnum m || m.enumIndex <= 1) continue;
                var mech = ((DOOR_MECHANISM_NAMES)m.enumIndex).ToString();
                if (m.enumIndex == 5 || m.enumIndex == 8) {
                    var package = child.functions_dictionary.Values.FirstOrDefault(f => composites.TryGetValue(f.function.AsUInt32, out var c) && c.name.EndsWith("\\Door_Package", StringComparison.OrdinalIgnoreCase));
                    object? sideEntity = null;
                    if (package != null) {
                        var pc = composites[package.function.AsUInt32];
                        var wanted = side.StartsWith("Front") ? "Door_Mechanism_Front" : "Door_Mechanism_Back";
                        sideEntity = pc.functions_dictionary.Values
                            .Where(f => commands.Utils.GetEntityName(pc, f).Equals(wanted, StringComparison.OrdinalIgnoreCase))
                            .Select(f => new { id = Hex(f.shortGUID.AsUInt32), name = commands.Utils.GetEntityName(pc, f) }).ToArray();
                    }
                    tools.Add(new { mechanism = mech, side, door = string.Join(" / ", nextLabels.Skip(1)), doorPath = Arr(next),
                        package = package == null ? null : Arr(new List<uint>(next) { package.shortGUID.AsUInt32 }), sideCandidates = sideEntity });
                    if (package == null) { stack.Add(fn); hackStations.Add(HackStation(child, fn, next, nextLabels, side, mech, stack)); stack.RemoveAt(stack.Count - 1); }
                } else otherMechanisms[mech] = otherMechanisms.GetValueOrDefault(mech) + 1;
            }
            stack.Add(fn);
            Walk(child, next, nextLabels, stack);
            stack.RemoveAt(stack.Count - 1);
            continue;
        }
        if (fid == DoorFn) { doors.Add(new { path = Arr(next), labels = string.Join(" / ", nextLabels.Skip(1)), position = Position(stack) }); continue; }
        if (fid == T(FunctionType.PickupSpawner)) {
            var row = new { path = Arr(next), spawner = true, labels = string.Join(" / ", nextLabels.Skip(1)), item = Str(P(fn, "item_name")) };
            if (cname.EndsWith("\\GCIP_WorldPickup", StringComparison.OrdinalIgnoreCase)) pickups.Add(row); else otherSpawners.Add(new { row.path, row.labels, composite = cname });
            continue;
        }
        if (fid == T(FunctionType.AddToInventory)) {
            // A static pickup is the runtime census shape (pickup_native.cpp Resolve/Identity): the
            // AddToInventory E2835CFB with its sibling InventoryItem F7A88FF5, i.e. pickup_common.
            if (fn.shortGUID.AsUInt32 == StaticAdd && comp.functions_dictionary.Values.Any(f => f.shortGUID.AsUInt32 == StaticItem && f.function.AsUInt32 == T(FunctionType.InventoryItem))) {
                var holder = stack.Count > 0 ? stack[^1] : null;
                pickups.Add(new { path = Arr(next), spawner = false, labels = string.Join(" / ", nextLabels.Skip(1)),
                                  item = holder == null ? null : Str(P(holder, "inventory_item")),
                                  quantity = holder == null ? null : (P(holder, "quantity")?.content as cInteger)?.value, position = Position(stack) });
            } else {
                Count("AddToInventory_other");
                otherPickupSources.Add(new { kind = "AddToInventory", composite = cname, labels = string.Join(" / ", nextLabels.Skip(1)),
                    items = comp.functions_dictionary.Values.Where(f => f.function.AsUInt32 == T(FunctionType.InventoryItem)).Select(f => Str(P(f, "itemName"))).Where(s => s != null).Distinct().ToArray() });
            }
            continue;
        }
        if (fid == T(FunctionType.Character)) {
            var isPlayer = P(fn, "is_player")?.content is cBool b && b.value;
            characters.Add(new {
                path = Arr(next), leaf = Hex(fn.shortGUID.AsUInt32), pair = Hex(Pair(next)),
                species = Species(comp, fn, stack), isPlayer,
                backstage = P(fn, "is_backstage")?.content is cBool bs && bs.value,
                holder = Archetype(), labels = string.Join(" / ", nextLabels.Skip(1)),
                displayModel = Str(P(fn, "display_model")), position = Position(stack, fn), pose = Pose(stack, fn),
                mission = nextLabels.FirstOrDefault(l => l.StartsWith("M") && l.Length > 3 && char.IsDigit(l[1]) && char.IsDigit(l[2])),
                alien = AlienFacts(stack) });
            continue;
        }
        if (fid == T(FunctionType.SwitchLevel)) {
            var inherited = AncestorStrings(stack);
            var target = Str(P(fn, "level_name")) ?? inherited.Values.FirstOrDefault(v => v.StartsWith("Production", StringComparison.OrdinalIgnoreCase) || v.StartsWith("DLC", StringComparison.OrdinalIgnoreCase));
            switches.Add(new { path = Arr(next), level = target, labels = string.Join(" / ", nextLabels.Skip(1)), inherited });
            continue;
        }
        if (fid == T(FunctionType.Checkpoint)) { checkpoints.Add(new { path = Arr(next), labels = string.Join(" / ", nextLabels.Skip(1)), parameters = Params(fn) }); continue; }
        if (fid == T(FunctionType.DebugCheckpoint)) {
            debugCheckpoints.Add(new { path = Arr(next), labels = string.Join(" / ", nextLabels.Skip(1)), section = Str(P(fn, "section")), position = Position(stack) });
            Count("DebugCheckpoint"); continue;
        }
        if (fid == T(FunctionType.LevelInfo)) { levelInfos.Add(new { labels = string.Join(" / ", nextLabels.Skip(1)), parameters = Params(fn) }); continue; }
        if (fid == T(FunctionType.SetAsActiveMissionLevel)) { activeMission.Add(new { labels = string.Join(" / ", nextLabels.Skip(1)), parameters = Params(fn) }); continue; }
        foreach (var t in new[] { FunctionType.PlayerTriggerBox, FunctionType.PathfindingAlienBackstageNode, FunctionType.NPC_AlienConfig,
                                  FunctionType.DebugCheckpoint, FunctionType.GameOver, FunctionType.GoToFrontend, FunctionType.MissionNumber,
                                  FunctionType.HackingGame, FunctionType.NPC_SetAlertness, FunctionType.CMD_GoTo, FunctionType.CMD_Idle,
                                  FunctionType.WEAPON_GiveToPlayer, FunctionType.PlayerUseTriggerBox, FunctionType.CHR_SetAlliance })
            if (fid == T(t)) Count(t.ToString());
    }
    active.Remove(comp.shortGUID.AsUInt32);
    compStack.RemoveAt(compStack.Count - 1);
}

var rootEntry = commands.EntryPoints[0];
Walk(rootEntry, new List<uint> { Root }, new List<string> { rootEntry.name }, new List<FunctionEntity>());

// Pickup census: every reachable instance of a composite with the runtime static shape (AddToInventory
// E2835CFB + InventoryItem F7A88FF5) is one static row, and every reachable GCIP_WorldPickup instance one
// spawner row. Counted by an independent instance walk; a mismatch fails the level.
var pickupCensus = new { staticInstances = 0, gcipInstances = 0 };
{
    var instances = new Dictionary<uint, int>(); var seen = new HashSet<uint>();
    void Reach(Composite c) {
        if (!seen.Add(c.shortGUID.AsUInt32)) return;   // a cycle: the walk skips it too
        instances[c.shortGUID.AsUInt32] = instances.GetValueOrDefault(c.shortGUID.AsUInt32) + 1;
        foreach (var f in c.functions_dictionary.Values) if (composites.TryGetValue(f.function.AsUInt32, out var ch)) Reach(ch);
        seen.Remove(c.shortGUID.AsUInt32);
    }
    Reach(rootEntry);
    bool Shape(Composite c) => c.functions_dictionary.Values.Any(f => f.shortGUID.AsUInt32 == StaticAdd && f.function.AsUInt32 == T(FunctionType.AddToInventory)) &&
                               c.functions_dictionary.Values.Any(f => f.shortGUID.AsUInt32 == StaticItem && f.function.AsUInt32 == T(FunctionType.InventoryItem));
    pickupCensus = new { staticInstances = commands.Entries.Where(Shape).Sum(c => instances.GetValueOrDefault(c.shortGUID.AsUInt32)),
                         gcipInstances = commands.Entries.Where(c => c.shortGUID.AsUInt32 == GcipWorldPickup || c.name.EndsWith("\\GCIP_WorldPickup", StringComparison.OrdinalIgnoreCase))
                                                         .Sum(c => instances.GetValueOrDefault(c.shortGUID.AsUInt32)) };
    var staticRows = pickups.Count(p => !(bool)p.GetType().GetProperty("spawner")!.GetValue(p)!);
    var spawnerRows = pickups.Count - staticRows;
    if (staticRows != pickupCensus.staticInstances || spawnerRows != pickupCensus.gcipInstances)
        throw new InvalidDataException($"Pickup census disagrees: {staticRows} static rows vs {pickupCensus.staticInstances} instances, {spawnerRows} spawner rows vs {pickupCensus.gcipInstances} GCIP instances.");
}

// Authored door order (tools/door-manifest walk: functions_dictionary order, recursing into composites).
var doorOrder = new List<string>();
var doorActive = new HashSet<uint>();
void DoorWalk(Composite comp, List<uint> path) {
    if (path.Count > 64 || !doorActive.Add(comp.shortGUID.AsUInt32)) throw new InvalidDataException("Cyclic or excessive composite hierarchy.");
    foreach (var fn in comp.functions_dictionary.Values) {
        composites.TryGetValue(fn.function.AsUInt32, out var child);
        if (child == null && fn.function.AsUInt32 != DoorFn) continue;
        var next = new List<uint>(path) { fn.shortGUID.AsUInt32 };
        if (fn.function.AsUInt32 == DoorFn) doorOrder.Add(string.Join("/", next.Select(Hex)));
        if (child != null) DoorWalk(child, next);
    }
    doorActive.Remove(comp.shortGUID.AsUInt32);
}
DoorWalk(rootEntry, new List<uint> { Root });
{
    string Key(object d) => string.Join("/", ((uint[])d.GetType().GetProperty("path")!.GetValue(d)!).Select(Hex));
    var byKey = doors.ToDictionary(Key);
    if (doorOrder.Count != doors.Count || doorOrder.Distinct().Count() != doorOrder.Count || doorOrder.Any(k => !byKey.ContainsKey(k)))
        throw new InvalidDataException("Authored door walk disagrees with the sorted walk.");
    doors = doorOrder.Select(k => byKey[k]).ToList();
}

// Archetype fingerprints: AIMP's native hooks pin entity IDs inside these shared definitions
// (Hiding Enter/Idle/Exit/flags, Door_Package children, mechanism switch/hacking nodes).
string[] archetypes = { "\\Hiding_logic_common", "\\Hiding_logic", "\\Door_Package", "\\Door_Mechanism", "\\GCIP_WorldPickup", "\\pickup_common",
                        "\\NPC_Logic", "\\Xenomorph_NPC", "\\Android_NPC", "\\Android_Heavy_NPC", "\\SpawnPositionSelect", "\\SwitchLevel",
                        "\\Traversal\\ladder_scalable", "\\Traversal\\Traversal_OneShot_OnSpline", "\\Door_floor_vent_logic" };
// Traversal: ladder_scalable's `traversal` instance 8DAE10D1 and the CMD_PlayAnimation leaves / PositionMarkers
// full_player_traversal.cpp starts on the copy (ladder leaves live in the `traversal` child's definition).
var traversalPinned = new uint[] { 0x8DAE10D1, 0x3D475EB0, 0x2BDB7708, 0xC866C5C1, 0x4EE877C0, 0xC1126A4B, 0x79AA944C, 0x9BA9A978, 0x796883AF,
                                   0x49B55D80, 0x7B080F53, 0xEE7C3C52, 0x55FE09AE, 0xD161AE07, 0x28318F13, 0x6D766FEC, 0x853C53C0,
                                   0x0F4ACC56, 0xA3EF65A4, 0x610F176A, 0x5E74F703, 0x85A9E025, 0x5733FBE0, 0x625F95F8, 0x2F5221B2,
                                   0xD2DDDF86, 0x80A7E0A5 };
var pinnedIds = new uint[] { 0x99446DBB, 0x63C31255, 0x4B140314, 0x5C56E569, 0xEB72150F, 0x061A1B20, 0x7D0E002A, 0x6E4011AC, 0x296AF3BB,
                             0xE27403BD, 0x49808DAF, 0xD56A5319, 0xD7D587D9, 0x57E3ABD8, 0xDEF5FEC9, 0x11C160BD, 0x2DFF01B2, 0x09DE34AE,
                             0x97A08BEC, 0xBD35EB16, 0xF6338908, 0xFC88C96B, 0x22032089, 0xEE103184, 0xE2835CFB, 0xB360341C }.Concat(traversalPinned).ToArray();
// A traversal definition's own ids plus those of every composite it instances (the ladder's leaves sit in its
// `traversal` child): emit_cpp.py keeps a traversal row only when every pinned id of its kind is there.
uint[] DeepIds(Composite c, HashSet<uint> seen) {
    if (!seen.Add(c.shortGUID.AsUInt32)) return Array.Empty<uint>();
    var ids = c.GetEntities().Select(e => e.shortGUID.AsUInt32).ToList();
    foreach (var f in c.functions_dictionary.Values) if (composites.TryGetValue(f.function.AsUInt32, out var ch)) ids.AddRange(DeepIds(ch, seen));
    return ids.Distinct().ToArray();
}
var traversalDefinitions = commands.Entries.Where(c => TraversalKind(c.name) != null).Select(c => {
    var ids = DeepIds(c, new HashSet<uint>());
    return new { name = c.name, guid = Hex(c.shortGUID.AsUInt32), kind = TraversalKind(c.name),
                 pinned = traversalPinned.Where(p => ids.Contains(p)).Select(Hex).ToArray() };
}).OrderBy(x => x.name).ToArray();
// Identity candidates: composite definitions with a THE_PLAYER Character (instanced or not; the copy's private
// identity is a TemporaryEntity of the definition, full_player_identity.cpp).
var identityCandidates = commands.Entries.Select(c => (c, chars: c.functions_dictionary.Values
        .Where(f => f.function.AsUInt32 == T(FunctionType.Character) && string.Equals(Str(P(f, "character_type")), "THE_PLAYER", StringComparison.OrdinalIgnoreCase)).ToList()))
    .Where(x => x.chars.Count > 0)
    .Select(x => new {
        name = x.c.name, guid = Hex(x.c.shortGUID.AsUInt32), entities = x.c.GetEntities().Count,
        characters = x.chars.OrderBy(f => f.shortGUID.AsUInt32).Select(f => new {
            id = Hex(f.shortGUID.AsUInt32), name = commands.Utils.GetEntityName(x.c, f),
            isPlayer = P(f, "is_player")?.content is cBool ip && ip.value,
            spawnOnReset = P(f, "spawn_on_reset")?.content is cBool so && so.value,
            attributeSet = Str(P(f, "attribute_set")), displayModel = Str(P(f, "display_model")) }).ToArray(),
        functions = x.c.functions_dictionary.Values.Select(f => composites.TryGetValue(f.function.AsUInt32, out var cc) ? "composite:" + cc.name
            : Enum.IsDefined(typeof(FunctionType), f.function.AsUInt32) ? ((FunctionType)f.function.AsUInt32).ToString() : "unknown:" + Hex(f.function.AsUInt32))
            .OrderBy(s => s, StringComparer.Ordinal).ToArray() })
    .OrderBy(x => x.name, StringComparer.OrdinalIgnoreCase).ToArray();
var fingerprints = commands.Entries.Where(c => archetypes.Any(a => c.name.EndsWith(a, StringComparison.OrdinalIgnoreCase)))
    .Select(c => {
        var ids = c.GetEntities().Select(e => e.shortGUID.AsUInt32).OrderBy(x => x).ToArray();
        var digest = Convert.ToHexString(SHA256.HashData(ids.SelectMany(BitConverter.GetBytes).ToArray()))[..16];
        return new { name = c.name, guid = Hex(c.shortGUID.AsUInt32), entities = ids.Length, idsDigest = digest,
                     pinned = pinnedIds.Where(p => ids.Contains(p)).Select(Hex).ToArray() };
    }).OrderBy(x => x.name).ToArray();

var displayModels = commands.Entries.Where(c => c.name.StartsWith("DisplayModel:", StringComparison.OrdinalIgnoreCase)).Select(c => c.name.Substring(13)).OrderBy(x => x).ToArray();
var species = characters.GroupBy(c => (string)c.GetType().GetProperty("species")!.GetValue(c)!).ToDictionary(g => g.Key, g => g.Count());
var duplicatePairs = characters.GroupBy(c => (string)c.GetType().GetProperty("leaf")!.GetValue(c)! + ":" + (string)c.GetType().GetProperty("pair")!.GetValue(c)!).Count(g => g.Count() > 1);
var result = new {
    schema = 4, level = levelName, source, sha256, bytes = bytes.Length,
    entryPoints = commands.EntryPoints.Select(e => e?.name).ToArray(),
    parserDiagnosticsLines = diagnostics.ToString().Split('\n').Length,
    summary = new {
        doors = doors.Count, pickups = pickups.Count, pickupSpawners = pickups.Count(p => (bool)p.GetType().GetProperty("spawner")!.GetValue(p)!),
        pickupCensus, otherPickupSources = otherPickupSources.Count,
        otherSpawners = otherSpawners.Count, hackStations = tools.Count, nonDoorHackStations = hackStations.Count, otherMechanisms, hidingPaths = hiding.Count,
        characters = characters.Count, species, duplicatePairs, switches = switches.Count, checkpoints = checkpoints.Count,
        missions = missions.Keys.ToArray(), displayModels = displayModels.Length, compositeVisits = visits, issues = issues.Count, counts,
        traversals = traversals.Count, identityCandidates = identityCandidates.Length },
    displayModels, fingerprints, switches, debugCheckpoints, checkpoints, levelInfos, activeMission, tools, hackStations, characters, doors, pickups, otherSpawners, otherPickupSources, hiding,
    traversals, traversalOther, traversalDefinitions, identityCandidates, issues = issues.Take(50)
};
Directory.CreateDirectory(Path.GetDirectoryName(output)!);
File.WriteAllText(output, JsonSerializer.Serialize(result, new JsonSerializerOptions { WriteIndented = true }));
if (entitiesOut != null) {
    // tools/script-surface record shape (the fields tools/trigger-manifest/generate.py reads), one entity per line.
    Directory.CreateDirectory(Path.GetDirectoryName(entitiesOut)!);
    using var detail = new StreamWriter(entitiesOut, false, new System.Text.UTF8Encoding(false)) { NewLine = "\n" };
    object Id(ShortGuid id) => new { uint32 = id.AsUInt32, hex = Hex(id.AsUInt32), label = id.ToString() };
    var compositeIds = commands.Entries.Select(c => c.shortGUID.AsUInt32).ToHashSet();
    detail.WriteLine(JsonSerializer.Serialize(new { meta = new { level = levelName, sha256, root = Id(rootEntry.shortGUID), rootName = rootEntry.name, format = "script-surface entity records" } }));
    foreach (var composite in commands.Entries) foreach (var entity in composite.GetEntities()) {
        var function = entity as FunctionEntity;
        var known = function != null && Enum.IsDefined(typeof(FunctionType), function.function.AsUInt32);
        string? type = function == null ? null : known ? ((FunctionType)function.function.AsUInt32).ToString()
                     : compositeIds.Contains(function.function.AsUInt32) ? "composite_reference" : "unknown_function";
        detail.WriteLine(JsonSerializer.Serialize(new {
            composite = new { name = composite.name, id = Id(composite.shortGUID) },
            entity = new { id = Id(entity.shortGUID), name = commands.Utils.GetEntityName(composite, entity), variant = entity.variant.ToString(), type,
                           function = function == null ? null : Id(function.function),
                           parameters = entity.parameters.Select(p => new { id = Id(p.name), variant = p.variant.ToString(), dataType = p.content?.dataType.ToString(), value = p.content?.ToString() }).ToArray(),
                           links = entity.childLinks.Select(l => new { id = Id(l.ID), sourceParameter = Id(l.thisParamID), targetEntity = Id(l.linkedEntityID), targetParameter = Id(l.linkedParamID) }).ToArray(),
                           aliasPath = (entity as AliasEntity)?.alias.path.Select(Id).ToArray(), proxyPath = (entity as ProxyEntity)?.proxy.path.Select(Id).ToArray() } }));
    }
}
if (tracksOut != null) {
    // The entity a track's path names, through aliases; null: a part of the scene that is not in this level.
    Entity? Bound(Composite? at, IEnumerable<ShortGuid> path, int depth = 0) {
        Entity? e = null;
        foreach (var id in path) {
            if (id.AsUInt32 == 0) break;
            e = at?.GetEntityByID(id);
            if (e is AliasEntity a && depth < 8) e = Bound(at, a.alias.path, depth + 1);
            if (e == null) return null;
            at = e is FunctionEntity f && composites.TryGetValue(f.function.AsUInt32, out var next) ? next : null;
        }
        return e;
    }
    var scenes = new List<object>();
    foreach (var composite in commands.Entries) foreach (var scene in composite.GetEntities().OfType<CAGEAnimation>()) {
        var players = scene.connections.Where(k => k.binding_type == ObjectType.CHARACTER)
            .Select(k => Bound(composite, k.connectedEntity.path)).OfType<FunctionEntity>().Where(e => e.function.AsUInt32 == T(FunctionType.VariableThePlayer))
            .Select(e => e.shortGUID.AsUInt32).Distinct().OrderBy(x => x).Select(Hex).ToArray();
        if (players.Length > 0) scenes.Add(new { composite = Hex(composite.shortGUID.AsUInt32), scene = Hex(scene.shortGUID.AsUInt32),
            name = composite.name.Split('\\', '/').Last() + "/" + commands.Utils.GetEntityName(composite, scene), players });
    }
    Directory.CreateDirectory(Path.GetDirectoryName(tracksOut)!);
    File.WriteAllText(tracksOut, JsonSerializer.Serialize(new { level = levelName, sha256, scenes }, new JsonSerializerOptions { WriteIndented = true }));
}
Console.WriteLine(JsonSerializer.Serialize(new { level = levelName, sha256 = sha256[..16], result.summary }));
return 0;

enum CHARACTER_CLASS_NAMES { PLAYER = 0, ALIEN = 1, ANDROID = 2, CIVILIAN = 3, SECURITY = 4, FACEHUGGER = 5, INNOCENT = 6, ANDROID_HEAVY = 7, MOTION_TRACKER = 8, MELEE_HUMAN = 9 }
enum DOOR_MECHANISM_NAMES { NONE = 0, BLANK = 1, KEYPAD = 2, LEVER = 3, BUTTON = 4, HACKING = 5, HIDDEN_KEYPAD = 6, HIDDEN_LEVER = 7, HIDDEN_HACKING = 8, HIDDEN_BUTTON = 9 }

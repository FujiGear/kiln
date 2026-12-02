// SPDX-License-Identifier: MIT
// TalentLoadout: ClientSkills.Unlock and ResetAll, the game's own skill requests sent for the local player
// (docs/kiln/services/skills.md, "From the local player's client"). Hosted client only: joined clients lack the
// acknowledgement required to safely chain requests; never start a destructive reset there.
//   Ctrl+Shift+7   saves the nodes your character has (kiln/data/talentloadout/loadout.txt)
//   Ctrl+Shift+8   resets the tree, then unlocks the saved nodes again
// What to take from it:
//   - one request at a time for the whole client: wait until a request is final before the next one, and read the tree
//     afterwards. A final state is not "unlocked": the server checks points, links and Runes and may refuse;
//   - the server unlocks a node only next to one the player has, so the loadout is applied in passes: each pass asks for
//     every saved node the tree does not show yet, and the passes stop when one changes nothing;
//   - the tree the client shows is the server's, a few steps late (ClientSkills.Nodes): read it after the request ends;
//   - ask CanRequest before anything is changed, and say why it is off (Capabilities.Why).
using Kiln;

namespace TalentLoadout;

public sealed class TalentLoadoutMod : Mod
{
    private const int MaxPasses = 12;
    private bool _busy;

    private string FilePath => Path.Combine(Context.DataDirectory, "loadout.txt");

    public override void OnLoad()
    {
        if (!Client.Available || !Client.IsClient) return;
        KeyBindings.Register("talentloadout.save", "Ctrl+Shift+7", () => Client.Post(Save), "Talent Loadout: save your skill nodes");
        KeyBindings.Register("talentloadout.apply", "Ctrl+Shift+8", () => Client.Post(() => _ = Apply()),
            "Talent Loadout: reset the tree and unlock the saved nodes again");
    }

    private void Save()
    {
        if (!ClientSkills.Available)
        {
            Log.Info($"TalentLoadout: the client's skill tree can't be read here: {Capabilities.Why(ClientSkills.Capability)}");
            return;
        }
        var nodes = ClientSkills.Unlocked.Select(n => n.Id).ToList();
        Directory.CreateDirectory(Context.DataDirectory);
        File.WriteAllLines(FilePath, nodes.Select(id => $"0x{id:x8}"));
        Log.Info($"TalentLoadout: saved {nodes.Count} node(s) to {FilePath}");
    }

    private async Task Apply()
    {
        if (_busy) return;
        if (!Client.IsHosting)
        {
            Log.Info("TalentLoadout: apply needs a hosted world; joined skill requests have no safe acknowledgement path yet");
            return;
        }
        if (!ClientSkills.CanRequest || !ClientSkills.Available)
        {
            Log.Info($"TalentLoadout: skill requests are off here: {Capabilities.Why(ClientSkills.RequestCapability)}");
            return;
        }
        if (!File.Exists(FilePath))
        {
            Log.Info("TalentLoadout: nothing saved yet (Ctrl+Shift+7)");
            return;
        }
        var wanted = File.ReadAllLines(FilePath).Select(l => Convert.ToUInt32(l.Trim(), 16)).ToHashSet();
        _busy = true;
        try
        {
            var reset = await Send(ClientSkills.ResetAll());
            Log.Info($"TalentLoadout: reset {reset}; {ClientSkills.Unlocked.Count} node(s) left");
            if (reset != ClientSkillRequestState.Consumed) return;
            for (var pass = 1; pass <= MaxPasses; pass++)
            {
                var have = ClientSkills.Unlocked.Select(n => n.Id).ToHashSet();
                var missing = wanted.Where(id => !have.Contains(id)).ToList();
                if (missing.Count == 0) break;
                foreach (var id in missing)
                    if (await Send(ClientSkills.Unlock(id)) != ClientSkillRequestState.Consumed) return;
                var gained = ClientSkills.Unlocked.Count(n => wanted.Contains(n.Id)) - have.Count(wanted.Contains);
                Log.Info($"TalentLoadout: pass {pass}: {missing.Count} asked, {gained} unlocked");
                if (gained == 0) break;  // the rest needs points, or a node the loadout does not have
            }
            var final = ClientSkills.Unlocked.Select(n => n.Id).ToHashSet();
            Log.Info($"TalentLoadout: {wanted.Count(final.Contains)} of {wanted.Count} saved node(s) unlocked; " +
                     $"{ClientSkills.Points}");
        }
        finally
        {
            _busy = false;
        }
    }

    // Waits on the main thread until the request is final, then a few steps for the tree the server sends back.
    private async Task<ClientSkillRequestState> Send(ClientSkillRequestResult r)
    {
        if (!r.Ok || r.Request is not { } q)
        {
            Log.Info($"TalentLoadout: refused ({r.Refusal}): {r.Reason}");  // Busy: another mod's request is open
            return ClientSkillRequestState.Unknown;
        }
        while (!q.IsFinal) await Client.NextTick();
        for (var i = 0; i < 10; i++) await Client.NextTick();
        return q.State;
    }
}

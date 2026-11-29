// SPDX-License-Identifier: MIT
namespace Kiln.Admin;

/// <summary>A refusal of a <c>/team</c> command: told to the player who typed it.</summary>
internal sealed class TeamRefusal(string message) : Exception(message);

/// <summary>How the team commands reach players (tests use a fake): a private line to an online player by SteamID64.</summary>
internal interface ITeamChat
{
    /// <summary>False when the player is not online.</summary>
    bool Tell(ulong steamId, string text);
    /// <summary>An online player by name (any case) or SteamID64: (SteamID64, name), or null.</summary>
    (ulong SteamId, string Name)? Online(string who);
    bool IsOnline(ulong steamId);
    /// <summary>Every online player with this name (any case). Names are not unique and anyone can take another's, so an
    /// invite by a name two players share is refused.</summary>
    IReadOnlyList<(ulong SteamId, string Name)> Named(string name);
}

/// <summary>The rules of the <c>/team</c> chat commands (spec 1.4): any player may use them (Kiln level Everyone);
/// leaders' rights are checked here. Answers are private lines (the caller's reply; <see cref="ITeamChat.Tell"/> for the
/// other player). Invites last <see cref="InviteMs"/>.</summary>
internal sealed class TeamRules(TeamStore teams, Func<PvpSettings> settings, ITeamChat chat, Func<long> nowMs, Logger log)
{
    public const long InviteMs = 5 * 60 * 1000;

    /// <summary>Owner 2026-11-29 (spec section 7, answer 6): <c>/team</c> only. True would also take chat lines that start
    /// with <c>!team</c> (TeamCommands.Register).</summary>
    public const bool AcceptBangTeam = false;

    private readonly Dictionary<(string Team, ulong Who), long> _invites = [];

    public IEnumerable<(string Team, ulong Who)> Invites
    {
        get
        {
            Expire();
            return _invites.Keys.ToArray();
        }
    }

    /// <summary><c>/team</c>: your team, its members and leaders, your invites.</summary>
    public string Show(ulong me, string myName)
    {
        teams.SeenAs(me, myName);
        Expire();
        var invites = _invites.Keys.Where(k => k.Who == me).Select(k => teams.Get(k.Team)?.Name).OfType<string>().ToArray();
        var inv = invites.Length == 0 ? "" : $" Invites waiting: {string.Join(", ", invites)} (/team join <team>).";
        if (teams.TeamOf(me) is not { } t)
            return "You are in no team." + inv + (settings().PlayersMayCreateTeams ? " Make one with /team create <name>." : "");
        return $"Team {t.Name}: {Members(t)}." + inv;
    }

    /// <summary><c>/team list</c>: every team with its size.</summary>
    public string List()
    {
        if (teams.Count == 0) return "There are no teams on this server.";
        return "Teams: " + string.Join("; ", teams.All.Select(t =>
            $"{t.Name} ({t.Members.Count} member{(t.Members.Count == 1 ? "" : "s")}, {t.Members.Count(chat.IsOnline)} online)"));
    }

    public string Create(ulong me, string myName, string name)
    {
        teams.SeenAs(me, myName);
        if (!settings().PlayersMayCreateTeams) throw new TeamRefusal("Only the server's admins make teams here.");
        var t = Wrap(() => teams.Create(name, me));
        teams.SeenAs(me, myName);
        log.Info($"kiln-admin: {myName} ({me}) made team '{t.Name}' ({t.Id})");
        return $"You made team {t.Name} and lead it. Invite players with /team invite <player>.";
    }

    public string Invite(ulong me, string myName, string who)
    {
        var t = Leading(me, myName);
        if (!ulong.TryParse(who.Trim(), out _) && chat.Named(who) is { Count: > 1 } same)
            throw new TeamRefusal($"{same.Count} players online are called {who.Trim()}, so a name could reach the wrong one. Ask the player for their SteamID64 and type /team invite <SteamID64>.");
        var target = chat.Online(who) ?? throw new TeamRefusal($"No player called {who} is online.");
        if (target.SteamId == me) throw new TeamRefusal("You are in your team already.");
        if (t.Has(target.SteamId)) throw new TeamRefusal($"{target.Name} is in your team already.");
        if (teams.TeamOf(target.SteamId) is { } other) throw new TeamRefusal($"{target.Name} is in team {other.Name}.");
        if (t.Members.Count >= TeamStore.MembersMax) throw new TeamRefusal($"Your team has {TeamStore.MembersMax} members already.");
        teams.SeenAs(target.SteamId, target.Name);
        _invites[(t.Id, target.SteamId)] = nowMs() + InviteMs;
        var told = chat.Tell(target.SteamId, $"{myName} invites you to team {t.Name}. Type /team join {t.Name} within 5 minutes, or /team decline {t.Name}.");
        log.Info($"kiln-admin: {myName} ({me}) invited {target.Name} ({target.SteamId}) to team '{t.Name}' ({(told ? "told" : "not told: not reachable now")})");
        return $"You invited {target.Name} to {t.Name}. The invite lasts 5 minutes.";
    }

    public string Join(ulong me, string myName, string team)
    {
        teams.SeenAs(me, myName);
        Expire();
        var t = teams.Find(team) ?? throw new TeamRefusal($"There is no team called {team}.");
        if (!_invites.Remove((t.Id, me))) throw new TeamRefusal($"You have no invite to {t.Name} (invites last 5 minutes).");
        if (!Wrap(() => teams.Join(t, me))) throw new TeamRefusal($"{t.Name} is full.");
        teams.SeenAs(me, myName);
        foreach (var k in _invites.Keys.Where(k => k.Who == me).ToList()) _invites.Remove(k);
        TellTeam(t, me, $"{myName} joined your team.");
        log.Info($"kiln-admin: {myName} ({me}) joined team '{t.Name}'");
        return $"You joined {t.Name}.";
    }

    public string Decline(ulong me, string myName, string team)
    {
        Expire();
        var t = teams.Find(team) ?? throw new TeamRefusal($"There is no team called {team}.");
        if (!_invites.Remove((t.Id, me))) throw new TeamRefusal($"You have no invite to {t.Name}.");
        TellLeaders(t, $"{myName} declined the invite to {t.Name}.");
        return $"You declined the invite to {t.Name}.";
    }

    public string Leave(ulong me, string myName)
    {
        var t = teams.TeamOf(me) ?? throw new TeamRefusal("You are in no team.");
        var gone = teams.Leave(t, me, commit: true);
        log.Info($"kiln-admin: {myName} ({me}) left team '{t.Name}'{(gone ? "; the team is gone (no members)" : "")}");
        if (gone)
        {
            foreach (var k in _invites.Keys.Where(k => k.Team == t.Id).ToList()) _invites.Remove(k);
            return $"You left {t.Name}. It had no other members, so it is gone.";
        }
        TellTeam(t, me, $"{myName} left your team." + (t.Leaders.Count == 1 && !t.Leads(me) ? $" {teams.NameOf(t.Leaders.First())} leads it." : ""));
        return $"You left {t.Name}.";
    }

    public string Remove(ulong me, string myName, string who)
    {
        var t = Leading(me, myName);
        var target = OneMember(t, who, "remove");
        if (target == me) throw new TeamRefusal("To leave your team, type /team leave.");
        teams.Leave(t, target, keepEmpty: true, commit: true);
        chat.Tell(target, $"{myName} removed you from team {t.Name}.");
        log.Info($"kiln-admin: {myName} ({me}) removed {teams.NameOf(target)} ({target}) from team '{t.Name}'");
        return $"You removed {teams.NameOf(target)} from {t.Name}.";
    }

    public string Lead(ulong me, string myName, string who)
    {
        var t = Leading(me, myName);
        var target = OneMember(t, who, "lead");
        if (t.Leads(target)) throw new TeamRefusal($"{teams.NameOf(target)} leads {t.Name} already.");
        teams.Promote(t, target);
        chat.Tell(target, $"{myName} made you a leader of team {t.Name}.");
        log.Info($"kiln-admin: {myName} ({me}) made {teams.NameOf(target)} ({target}) a leader of team '{t.Name}'");
        return $"{teams.NameOf(target)} leads {t.Name} with you now.";
    }

    private Team Leading(ulong me, string myName)
    {
        teams.SeenAs(me, myName);
        var t = teams.TeamOf(me) ?? throw new TeamRefusal("You are in no team.");
        if (!t.Leads(me)) throw new TeamRefusal($"Only a leader of {t.Name} can do that.");
        return t;
    }

    /// <summary>The one member a leader names (a SteamID64, or a name only one member goes by).</summary>
    private ulong OneMember(Team t, string who, string command)
    {
        var found = teams.MembersNamed(t, who);
        if (found.Count > 1)
            throw new TeamRefusal($"{found.Count} members of {t.Name} are called {who.Trim()}. Ask the one you mean for their SteamID64 and type /team {command} <SteamID64>.");
        return found.Count == 1 ? found[0] : throw new TeamRefusal($"{who} is not in your team.");
    }

    private string Members(Team t) => string.Join(", ", t.Members.Select(m =>
        teams.NameOf(m) + (t.Leads(m) ? " (leader)" : "") + (chat.IsOnline(m) ? "" : " (away)")));

    private void TellTeam(Team t, ulong except, string text)
    {
        foreach (var m in t.Members)
            if (m != except) chat.Tell(m, text);
    }

    private void TellLeaders(Team t, string text)
    {
        foreach (var m in t.Leaders) chat.Tell(m, text);
    }

    private void Expire()
    {
        var now = nowMs();
        foreach (var k in _invites.Where(i => i.Value <= now).Select(i => i.Key).ToList()) _invites.Remove(k);
    }

    private static T Wrap<T>(Func<T> f)
    {
        try
        {
            return f();
        }
        catch (AdminError e)
        {
            throw new TeamRefusal(char.ToUpperInvariant(e.Message[0]) + e.Message[1..] + (e.Message.EndsWith('.') ? "" : "."));
        }
    }
}

/// <summary>The <c>/team</c> chat commands (Kiln level Everyone, nodes kiln-admin.command.team.*): the glue between
/// Kiln.Chat and <see cref="TeamRules"/>.</summary>
internal sealed class TeamCommands(TeamRules rules)
{
    private static (ulong, string) Me(CommandContext c)
    {
        var steam = c.Source.SteamId != 0 ? c.Source.SteamId : Ops.LabAccounts && Players.Available ? Ops.PlayerKey(Players.Find(c.Source.Player)) : 0;
        if (!c.Source.IsPlayer || steam == 0) c.Fail("Teams are for players in the world.");
        return (steam, c.Source.Name);
    }

    private static void Run(CommandContext c, Func<ulong, string, string> f)
    {
        var (me, name) = Me(c);
        try
        {
            c.Reply(f(me, name));
        }
        catch (TeamRefusal r)
        {
            c.Fail(r.Message);
        }
    }

    [Command("team", Description = "your team; /team create, invite, join, decline, leave, remove, lead, list")]
    private void Show(CommandContext c) => Run(c, rules.Show);

    [Command("team list", Description = "every team on the server")]
    private void List(CommandContext c) => c.Reply(rules.List());

    [Command("team create", Description = "makes a team that you lead (when the server allows it)")]
    private void Create(CommandContext c, [Greedy] string name) => Run(c, (me, n) => rules.Create(me, n, name));

    [Command("team invite", Description = "invites an online player to your team (leaders)")]
    private void Invite(CommandContext c, [Greedy] string player) => Run(c, (me, n) => rules.Invite(me, n, player));

    [Command("team join", Description = "accepts an invite")]
    private void Join(CommandContext c, [Greedy] string team) => Run(c, (me, n) => rules.Join(me, n, team));

    [Command("team decline", Description = "declines an invite")]
    private void Decline(CommandContext c, [Greedy] string team) => Run(c, (me, n) => rules.Decline(me, n, team));

    [Command("team leave", Description = "leaves your team")]
    private void Leave(CommandContext c) => Run(c, rules.Leave);

    [Command("team remove", Description = "removes a member from your team (leaders)")]
    private void Remove(CommandContext c, [Greedy] string player) => Run(c, (me, n) => rules.Remove(me, n, player));

    [Command("team lead", Description = "makes a member a leader too (leaders)")]
    private void Lead(CommandContext c, [Greedy] string player) => Run(c, (me, n) => rules.Lead(me, n, player));

    /// <summary>Registers the commands; with <see cref="TeamRules.AcceptBangTeam"/> also runs <c>!team ...</c> lines as
    /// <c>/team ...</c>.</summary>
    public static IReadOnlyList<CommandRegistration> Register(TeamRules rules)
    {
        var regs = Commands.RegisterAll(new TeamCommands(rules));
#pragma warning disable CS0162 // the !team switch is a constant (owner's answer); kept so it is one edit away
        if (TeamRules.AcceptBangTeam)
            Events.On<ChatMessageEvent>(e =>
            {
                if (e.IsCommand || !e.Text.StartsWith("!team", StringComparison.OrdinalIgnoreCase) || e.Sender.IsNone) return;
                if (e.Text.Length > 5 && e.Text[5] != ' ') return;
                e.Cancel();
                Commands.Execute(CommandSource.ForPlayer(e.Sender, e.SenderName), "/" + e.Text[1..]);
            });
#pragma warning restore CS0162
        return regs;
    }
}

/// <summary>Players through Kiln.Players and Kiln.Chat.</summary>
internal sealed class GameTeamChat : ITeamChat
{
    public bool Tell(ulong steamId, string text)
    {
        if (Ops.PlayerByKey(steamId) is not { InGame: true } p) return false;
        try { return Chat.Tell(p.Entity, text); }
        catch (InvalidOperationException) { return false; }
    }

    public (ulong SteamId, string Name)? Online(string who)
    {
        who = who.Trim();
        var p = ulong.TryParse(who, out var id) ? Ops.PlayerByKey(id) : Players.Find(who);
        return p is { InGame: true } && Ops.PlayerKey(p) is var key and not 0 ? (key, p.Name) : null;
    }

    public bool IsOnline(ulong steamId) => Ops.PlayerByKey(steamId) is { InGame: true };

    public IReadOnlyList<(ulong SteamId, string Name)> Named(string name)
    {
        name = name.Trim();
        if (name.Length == 0 || !Players.Available) return [];
        return [.. Players.All.Where(p => p.InGame && string.Equals(p.Name?.Trim(), name, StringComparison.OrdinalIgnoreCase))
            .Select(p => (Ops.PlayerKey(p), p.Name)).Where(p => p.Item1 != 0)];
    }
}

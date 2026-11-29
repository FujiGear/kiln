// SPDX-License-Identifier: MIT
// G1b's lab probe: decides kiln:gate requests (GateRequestEvent) so a lab peer sees each path of the server's side: no
// mod accepts (gate:server_owned), a mod refuses (gate:refused_by:gate-lab), a mod accepts (the request goes to the
// server's Gate under this mod's owner; its outcome comes back to the peer).
using Kiln;

namespace GateLab;

public sealed class GateLabMod : Mod
{
    public override void OnLoad() => Log.Info("gate-lab: loaded; deciding kiln:gate requests (probe.accept, probe.refuse)");

    [Subscribe]
    private void OnRequest(GateRequestEvent e)
    {
        var what = e.Field switch
        {
            "probe.accept" => "accept",
            "probe.refuse" => "refuse",
            _ => "leave",
        };
        if (what == "accept") e.Accept();
        else if (what == "refuse") e.Refuse("the lab probe says no");
        Log.Info($"gate-lab: request {e.Ref} from {e.Sender.Name} (mod {e.Mod}, kind {e.Kind}, op {e.Op}, value {e.Value ?? "none"}, " +
                 $"targets sender {e.TargetsSender}): {what}");
    }
}

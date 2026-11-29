// SPDX-License-Identifier: MIT
// The smallest mod: says hello in the log and adds a chat command.
using Kiln;

public sealed class Hello : Mod
{
    public override void OnLoad()
    {
        Log.Info("Hello from a Kiln mod");
        Chat.Command("hello", ctx => ctx.Reply("Hello!"));
    }
}

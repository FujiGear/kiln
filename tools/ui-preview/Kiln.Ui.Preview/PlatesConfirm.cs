// SPDX-License-Identifier: MIT
// Plate 11 (Kiln's confirmation over Settings), lane C5's scene: C3's Settings page open on Flame Altars' form in C1's shell
// (PlatesSettings.Scene), then Kiln's own question as the Settings page asks it for Reset to defaults
// (ConfirmPanel.Ask(ConfirmQuestion.ResetSettings("Flame Altars"))): the panel over the shell with its own hints. Its own
// file, so the lanes' files never meet.
using System.Runtime.CompilerServices;

#pragma warning disable CA2255 // the preview's own start: its scene table gets the confirmation's scene

namespace Kiln.UiPreview;

internal static unsafe class PlatesConfirm
{
    [ModuleInitializer]
    internal static void Register() => PlateScenes.Use("confirm", "C5", Scene);

    private sealed class Withdraw(ConfirmRequest request) : IDisposable
    {
        public void Dispose() => request.Withdraw();  // never answered: the next scene starts with no question up
    }

    private static void Scene(PlateRun r)
    {
        PlatesSettings.Scene(r, "flame-altars", "flame-altars/mapAndCompass.showAltarPins");  // the plate inspects Show altar pins
        if (ConfirmPanel.Ask(ConfirmQuestion.ResetSettings("Flame Altars"), _ => { }) is not { } request)
        {
            r.NotImplemented("dialog", "no Kiln surface took the question (the shell is not open in this tree)");
            r.Settle();
            return;
        }
        r.Owned.Add(new Withdraw(request));
        Plates.Mouse(-1000, -1000, 0);  // the pointer away: the safe choice keeps the focus it starts with
        r.Settle(8);                    // the panel's rise and the game's art for its frame
    }
}

// SPDX-License-Identifier: MIT
// The game's GPU frame clock (kiln.render v8 gpu_frames, 0.2.0-dev.32.17, kiln#184; docs/kiln/render.md "GPU frame clock").
namespace Kiln;

/// <summary>The game's GPU frame clock (<see cref="Render.GpuFrames"/>): the frame counters on the game's own graphics
/// device, read as they are. Since 0.2.0-dev.32.17.
/// A mod that fills one of the game's UI images itself and reuses it (a map tile, say) stamps the image with
/// <see cref="Next"/> in every frame that draws it, and may refill or reuse it once <see cref="IsFinished"/> says the
/// stamped frame finished: the GPU has run every command of that frame then. These are the numbers the game's own fence
/// wait keeps, not a guess such as <see cref="FramesInFlight"/> + 2.
/// When a refilled image shows: the game's image upload lands in the frame being built (<see cref="Next"/> at that time).
/// Draws recorded in earlier frames never see the new pixels; every draw recorded in that frame and later does. So refill
/// an image only when no draw with its old meaning is recorded in that frame or later, and upload whole images (the
/// upload discards the old contents first).</summary>
/// <param name="Available">The numbers are the game's own. False: they are 0 and <paramref name="Detail"/> says why (a
/// dedicated server, this game build or Kiln's checks turned the clock off, or the game has not drawn a frame yet).</param>
/// <param name="Next">The frame the game's renderer builds now: stamp each use of an image with it (only while
/// <paramref name="Available"/>: it is 0 otherwise). The game's first frame is 1.</param>
/// <param name="Submitted">The last frame the game handed to the GPU.</param>
/// <param name="Completed">Every frame up to and including this one has finished on the GPU.</param>
/// <param name="FramesInFlight">How many frames the GPU may work on at once (2 on the game builds measured).</param>
/// <param name="Detail">Why the clock is not available, in words; empty when it is. Never null from
/// <see cref="Render.GpuFrames"/>.</param>
public readonly record struct GpuFrameClock(bool Available, long Next, long Submitted, long Completed, int FramesInFlight, string Detail)
{
    /// <summary>The GPU finished every command of <paramref name="frame"/> (a <see cref="Next"/> you stamped an image
    /// with): true once <see cref="Completed"/> reached it. Always false while the clock is not
    /// <see cref="Available"/>. Since 0.2.0-dev.32.17.</summary>
    /// <param name="frame">The frame stamp to check.</param>
    public bool IsFinished(long frame) => Available && Completed >= frame;
}

public static partial class Render
{
    /// <summary>The game's GPU frame clock (<see cref="GpuFrames"/>): the sigdb feature that finds the game's frame counters on
    /// this build (all four supported client builds have it). Kiln lowers it when its checks of the counters fail, when the
    /// character preview's frame link (its way to the game's graphics device) is not in, or with a kiln.render older than
    /// 0.2.0-dev.32.17. Unavailable with reason wrong-side in a dedicated server. Since 0.2.0-dev.32.17.</summary>
    public const string GpuFramesCapability = "render.gpu_frames";

    /// <summary><see cref="GpuFramesCapability"/> is available now. Since 0.2.0-dev.32.17.</summary>
    [AnyThread]
    public static bool GpuFramesAvailable => Capabilities.Is(GpuFramesCapability);

    /// <summary>The game's GPU frame clock now (<see cref="GpuFrameClock"/>): Available with the game's numbers, or not
    /// with the reason in Detail (never null). Cheap: a few reads of the game's memory, and no lock of Kiln's or the
    /// game's. Any thread. Since 0.2.0-dev.32.17.</summary>
    [AnyThread]
    public static unsafe GpuFrameClock GpuFrames
    {
        get
        {
            if (RenderNative.ReadGpuFrames() is not { } g)
                return new GpuFrameClock(false, 0, 0, 0, 0,
                    UiCaps.DedicatedServer ? UiCaps.GpuFramesServerText
                    : !RenderNative.Available ? "kiln.render is not here"
                    : !RenderNative.HasGpuFrames ? "kiln.render has no GPU frame clock (older than 0.2.0-dev.32.17)"
                    : "kiln.render's gpu_frames failed");
            var detail = RenderNative.Text(g.Detail, 128);
            return g.Available != 0
                ? new GpuFrameClock(true, (long)g.Next, (long)g.Submitted, (long)g.Completed, (int)g.FramesInFlight, "")
                : new GpuFrameClock(false, 0, 0, 0, 0, detail.Length > 0 ? detail : "the GPU frame clock is not available");
        }
    }
}

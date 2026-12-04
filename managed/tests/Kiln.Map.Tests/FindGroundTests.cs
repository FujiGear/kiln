// SPDX-License-Identifier: MIT
using Kiln;
using Xunit;

namespace MapTests;

public sealed class FindGroundTests
{
    // A vertical column of whole voxel cells, not a physics/collider fake. Like the raw game ray, an occupied origin
    // hits itself at distance zero. Air origins hit the highest solid cell below them, even across several segments.
    private sealed class Column : IMapGroundWorld
    {
        public List<(double Bottom, double Top)> Solids { get; } = [];
        public List<(WorldPosition From, double Down)> Rays { get; } = [];
        public List<TimeSpan> Loads { get; } = [];
        public Func<WorldPosition, double, VoxelRayResult?>? Override;
        public Action? OnLoad;
        public bool LoadOk = true;
        public bool CanWait { get; set; } = true;
        public VoxelGrid? Grid { get; set; } = new(0.5, default, 20480, 20480, 256, 6);
        public long NowMs { get; private set; }
        public int Ticks { get; private set; }
        public int MaxRaysPerTick = int.MaxValue;
        public int LoadMilliseconds;
        public int RayMilliseconds;
        private int _thisTick;

        public VoxelRayResult GroundBelow(WorldPosition from, double down)
        {
            if (!double.IsFinite(from.Y) || !(down > 0 && down <= Queries.MaxRayLength)) throw new ArgumentException("not a ray");
            Rays.Add((from, down));
            if (_thisTick++ >= MaxRaysPerTick) return Refused("BudgetExceeded");
            NowMs += RayMilliseconds;
            if (Override?.Invoke(from, down) is { } answer) return answer;
            if (Solids.Any(s => from.Y >= s.Bottom && from.Y < s.Top)) return Hit(from, 0);
            foreach (var solid in Solids.OrderByDescending(s => s.Top))
                if (solid.Top < from.Y && solid.Top >= from.Y - down)
                    return Hit(new WorldPosition(from.X, solid.Top, from.Z), from.Y - solid.Top);
            return new(true, null, null);
        }

        public Task<bool> Load(WorldPosition from, WorldPosition to, TimeSpan timeout)
        {
            Assert.Equal(-200, from.Y);
            Loads.Add(timeout);
            NowMs += LoadMilliseconds;
            OnLoad?.Invoke();
            return Task.FromResult(LoadOk);
        }

        public List<string> Lines { get; } = [];
        public void Debug(string line) => Lines.Add(line);

        public Task NextTick()
        {
            Ticks++;
            NowMs += 10;
            _thisTick = 0;
            return Task.CompletedTask;
        }
    }

    private static VoxelRayResult Hit(WorldPosition p, double distance) => new(true, null, new(p, distance, 2408435457, 0xff1c));
    private static VoxelRayResult Refused(string why) => new(false, why, null);
    private static MapActionRequest Request(Column column) => new("ground", "test", new EntityId(1), "player", 0,
        new WorldPosition(7684.06, 0, 1531.44), null, null) { GroundWorld = column };

    [Fact]
    public void A_surface_is_a_positive_distance_downward_crossing()
    {
        var c = new Column();
        c.Solids.Add((-200, 1400));
        Assert.Equal(new WorldPosition(7684.06, 1400, 1531.44), Request(c).FindGround());
        Assert.Single(c.Rays);
    }

    [Fact]
    public void Clear_upper_segments_allow_the_first_lower_surface_not_a_still_lower_floor()
    {
        var c = new Column();
        c.Solids.AddRange([(-200, 100), (450, 500)]);
        Assert.Equal(500, Request(c).FindGround()!.Value.Y);
        Assert.True(c.Rays.Count > 1);
    }

    [Fact]
    public void An_inside_origin_is_skipped_until_air_then_the_next_floor()
    {
        var c = new Column();
        c.Solids.AddRange([(90, 110), (-200, 60)]);
        Assert.Equal(60, Request(c).FindGround(100)!.Value.Y);
        Assert.True(c.Rays.Count > 2);
    }

    [Fact]
    public void A_single_air_cell_between_stacked_solids_is_not_skipped()
    {
        var c = new Column();
        c.Solids.AddRange([(98, 110), (-200, 97.5)]);
        Assert.Equal(97.5, Request(c).FindGround(100)!.Value.Y);
    }

    [Fact]
    public void Cell_steps_use_the_running_grids_spacing_and_origin()
    {
        var c = new Column { Grid = new(0.25, new WorldPosition(0, 0.125, 0), 40000, 40000, 512, 7) };
        c.Solids.AddRange([(98.125, 110.125), (-200, 97.875)]);
        Assert.Equal(97.875, Request(c).FindGround(100)!.Value.Y);
    }

    [Fact]
    public void An_entirely_solid_column_has_no_air_to_solid_crossing()
    {
        var c = new Column();
        c.Solids.Add((-300, 1600));
        Assert.Null(Request(c).FindGround(100));
    }

    [Fact]
    public void An_inside_origin_without_grid_geometry_is_unresolved_not_ground()
    {
        var c = new Column { Grid = null };
        c.Solids.Add((-300, 1600));
        Assert.Null(Request(c).FindGround(100));
    }

    [Theory]
    [InlineData("NotLoaded")]
    [InlineData("OutOfGrid")]
    [InlineData("BudgetExceeded")]
    [InlineData("FrameBudget")]
    [InlineData("WorldNotReady")]
    [InlineData("InvalidHit")]
    public void An_unresolved_upper_segment_does_not_let_a_lower_hit_claim_to_be_first(string reason)
    {
        var c = new Column { Override = (p, _) => p.Y > 990 ? Refused(reason) : null };
        c.Solids.Add((-200, 600));
        Assert.Null(Request(c).FindGround());
    }

    [Fact]
    public void An_unloaded_segment_after_clear_air_still_blocks_a_lower_hit()
    {
        var c = new Column { Override = (p, _) => p.Y == 1245 ? Refused("NotLoaded") : null };
        c.Solids.Add((-200, 600));
        Assert.Null(Request(c).FindGround());
    }

    [Fact]
    public void The_reported_fourth_origin_is_not_a_surface_after_unknown_upper_rays()
    {
        var c = new Column { Override = (p, _) => p.Y > 735 ? Refused("NotLoaded") : null };
        c.Solids.Add((-200, 800));
        Assert.Null(Request(c).FindGround());
    }

    [Fact]
    public void The_last_ray_stops_at_the_lower_search_bound()
    {
        var c = new Column();
        c.Solids.Add((-300, -220));
        Assert.Null(Request(c).FindGround());
        Assert.All(c.Rays, r => Assert.True(r.From.Y - r.Down >= -200));
    }

    [Theory]
    [InlineData(-200)]
    [InlineData(-300)]
    [InlineData(double.NaN)]
    [InlineData(double.PositiveInfinity)]
    public void An_empty_or_invalid_range_returns_null(double fromHeight)
    {
        Assert.Null(Request(new Column()).FindGround(fromHeight));
    }

    [Fact]
    public void A_positive_reported_distance_with_the_hit_still_at_the_origin_is_not_a_surface()
    {
        var c = new Column { Override = (p, _) => Hit(p, 1) };
        Assert.Null(Request(c).FindGround(100));
    }

    [Fact]
    public async Task Async_loads_an_unknown_upper_segment_before_accepting_its_surface()
    {
        var loaded = false;
        var c = new Column { Override = (p, _) => !loaded && p.Y > 735 ? Refused("NotLoaded") : null };
        c.Solids.Add((-200, 800));
        c.OnLoad = () => loaded = true;
        Assert.Equal(800, (await Request(c).FindGroundAsync())!.Value.Y);
        Assert.Single(c.Loads);
    }

    [Fact]
    public async Task Async_waits_for_the_rays_cell_cache_after_tiles_load()
    {
        var c = new Column();
        c.Override = (_, _) => c.Ticks < 3 ? Refused("NotLoaded") : null;
        c.Solids.Add((-200, 800));
        Assert.Equal(800, (await Request(c).FindGroundAsync())!.Value.Y);
        Assert.Single(c.Loads);
        Assert.Equal(3, c.Ticks);
    }

    [Fact]
    public async Task A_loaded_clear_column_needs_neither_loading_nor_retries()
    {
        var c = new Column();
        Assert.Null(await Request(c).FindGroundAsync());
        Assert.Empty(c.Loads);
        Assert.Equal(0, c.Ticks);
    }

    [Fact]
    public async Task Async_resumes_a_budget_limited_search_instead_of_repeating_its_upper_rays()
    {
        var c = new Column { MaxRaysPerTick = 2 };
        c.Solids.Add((-200, 100));
        Assert.Equal(100, (await Request(c).FindGroundAsync())!.Value.Y);
        Assert.Empty(c.Loads);
        Assert.InRange(c.Ticks, 1, 5);
    }

    [Fact]
    public async Task Async_can_leave_a_thick_solid_across_budget_limited_steps()
    {
        var c = new Column { MaxRaysPerTick = 8 };
        c.Solids.AddRange([(80, 110), (-200, 60)]);
        Assert.Equal(60, (await Request(c).FindGroundAsync(100))!.Value.Y);
        Assert.Empty(c.Loads);
        Assert.True(c.Ticks > 1);
    }

    [Fact]
    public async Task Async_still_loads_if_a_resumed_budget_limited_ray_finds_missing_data()
    {
        var loaded = false;
        var c = new Column { MaxRaysPerTick = 2, Override = (p, _) => !loaded && p.Y <= 990 ? Refused("NotLoaded") : null };
        c.OnLoad = () => loaded = true;
        c.Solids.Add((-200, 100));
        Assert.Equal(100, (await Request(c).FindGroundAsync())!.Value.Y);
        Assert.Single(c.Loads);
    }

    [Fact]
    public async Task A_failed_load_returns_null_without_retrying_rays()
    {
        var c = new Column { Override = (_, _) => Refused("NotLoaded"), LoadOk = false };
        Assert.Null(await Request(c).FindGroundAsync());
        Assert.Single(c.Loads);
        Assert.Equal(0, c.Ticks);
    }

    // 32.18 (world_ground on ground nobody visited): the rays' cell cache can take seconds after the load. The search
    // keeps retrying until the caller's timeout; Kiln has no retry count of its own (before: 50, "retry-cap").
    [Fact]
    public async Task Data_that_needs_more_than_fifty_retries_is_still_found_within_the_timeout()
    {
        var c = new Column();
        c.Override = (_, _) => c.Ticks < 160 ? Refused("NotLoaded") : null;  // 160 steps of 10 ms: 1.6 s after the load
        c.Solids.Add((-200, 800));
        Assert.Equal(800, (await Request(c).FindGroundAsync(timeout: TimeSpan.FromMilliseconds(4000)))!.Value.Y);
        Assert.Single(c.Loads);
        Assert.Equal(160, c.Ticks);
        Assert.Empty(c.Lines);
    }

    [Fact]
    public async Task World_grounds_search_on_unvisited_ground_keeps_going_past_fifty_retries()
    {
        // Kiln.Admin's world_ground calls this same finder with its own label and the request's timeoutMs.
        var c = new Column();
        c.Override = (_, _) => c.Ticks < 200 ? Refused("NotLoaded") : null;
        c.Solids.Add((-200, 412.5));
        var outcome = await MapGroundFinder.FindAsync(new WorldPosition(1, 0, 2), 1500, TimeSpan.FromMilliseconds(10_000), c,
            load: true, label: "world_ground");
        Assert.Equal(412.5, outcome.Ground!.Value.Y);
        Assert.True(outcome.Resolved);
        Assert.Null(outcome.NullReason);
        Assert.Single(c.Loads);
    }

    // 32.18: Timeout.InfiniteTimeSpan (-1 ms) is .NET's "no end". The finder read it as a budget already spent: null with
    // reason=deadline at once, no load and no retry, so on the old code the first assert fails (null). It searches without
    // a deadline now and hands Build.Load no deadline either (InfiniteTimeSpan, not a number of milliseconds).
    [Fact]
    public async Task An_infinite_timeout_searches_without_a_deadline()
    {
        var c = new Column();
        c.Override = (_, _) => c.Ticks < 500 ? Refused("NotLoaded") : null;  // 5 s of steps after the load
        c.Solids.Add((-200, 800));
        Assert.Equal(800, (await Request(c).FindGroundAsync(timeout: Timeout.InfiniteTimeSpan))!.Value.Y);
        Assert.Equal(Timeout.InfiniteTimeSpan, Assert.Single(c.Loads));
        Assert.Equal(500, c.Ticks);
        Assert.Empty(c.Lines);
    }

    [Fact]
    public async Task Persistently_unknown_data_retries_until_the_callers_timeout()
    {
        var c = new Column { Override = (_, _) => Refused("NotLoaded") };
        Assert.Null(await Request(c).FindGroundAsync(timeout: TimeSpan.FromMilliseconds(4000)));
        Assert.Single(c.Loads);
        Assert.Equal(400, c.Ticks);   // every 10 ms step up to the 4 s the caller gave
        Assert.True(c.NowMs >= 4000);
    }

    [Fact]
    public async Task The_deadline_stops_queries_even_when_the_next_tick_finally_makes_data_available()
    {
        var c = new Column();
        c.Override = (_, _) => c.NowMs < 30 ? Refused("NotLoaded") : null;
        c.Solids.Add((-200, 800));
        Assert.Null(await Request(c).FindGroundAsync(timeout: TimeSpan.FromMilliseconds(25)));
        Assert.Equal(3, c.Ticks);
    }

    [Fact]
    public async Task A_load_that_consumes_the_budget_does_not_get_a_final_unbudgeted_scan()
    {
        var loaded = false;
        var c = new Column { Override = (_, _) => loaded ? null : Refused("NotLoaded"), LoadMilliseconds = 30 };
        c.OnLoad = () => loaded = true;
        c.Solids.Add((-200, 800));
        Assert.Null(await Request(c).FindGroundAsync(timeout: TimeSpan.FromMilliseconds(25)));
        Assert.Single(c.Rays);
    }

    [Fact]
    public async Task An_expired_budget_does_not_query_even_a_loaded_surface()
    {
        var c = new Column();
        c.Solids.Add((-200, 1400));
        Assert.Null(await Request(c).FindGroundAsync(timeout: TimeSpan.Zero));
        Assert.Empty(c.Rays);
        Assert.Empty(c.Loads);
    }

    [Theory]
    [InlineData(false)]
    [InlineData(true)]
    public async Task The_deadline_is_checked_between_rays_in_initial_and_resumed_scans(bool resume)
    {
        var c = new Column { RayMilliseconds = 10 };
        if (resume) c.Override = (_, _) => c.Ticks == 0 ? Refused("BudgetExceeded") : null;
        c.Solids.Add((-200, 100));
        Assert.Null(await Request(c).FindGroundAsync(timeout: TimeSpan.FromMilliseconds(45)));
        Assert.Equal(5 - (resume ? 1 : 0), c.Rays.Count);
        Assert.Equal(resume ? 1 : 0, c.Ticks);
        Assert.Empty(c.Loads);
    }

    [Fact]
    public async Task A_ray_that_finishes_after_the_deadline_cannot_return_ground()
    {
        var c = new Column { RayMilliseconds = 30 };
        c.Solids.Add((-200, 1400));
        Assert.Null(await Request(c).FindGroundAsync(timeout: TimeSpan.FromMilliseconds(25)));
        Assert.Single(c.Rays);
        Assert.Empty(c.Loads);
    }

    [Fact]
    public async Task Zero_time_left_or_no_mod_context_does_not_load_or_wait()
    {
        var c = new Column { Override = (_, _) => Refused("NotLoaded") };
        Assert.Null(await Request(c).FindGroundAsync(timeout: TimeSpan.Zero));
        c.CanWait = false;
        Assert.Null(await Request(c).FindGroundAsync());
        Assert.Empty(c.Loads);
        Assert.Equal(0, c.Ticks);
    }

    [Fact]
    public void An_unavailable_or_wrong_thread_query_is_not_a_surface()
    {
        var c = new Column { Override = (_, _) => throw new InvalidOperationException("not a tick") };
        Assert.Null(Request(c).FindGround());
    }

    // kiln#177: every null from FindGroundAsync leaves exactly one debug line with its reason; a found surface leaves none.
    private static string Line(Column c) => Assert.Single(c.Lines);

    [Fact]
    public async Task A_found_surface_logs_nothing()
    {
        var c = new Column();
        c.Solids.Add((-200, 1400));
        Assert.NotNull(await Request(c).FindGroundAsync());
        Assert.Empty(c.Lines);
    }

    [Fact]
    public async Task A_clear_column_logs_no_crossing()
    {
        var c = new Column();
        Assert.Null(await Request(c).FindGroundAsync(timeout: TimeSpan.FromMilliseconds(4000)));
        Assert.Equal("FindGroundAsync null: reason=no-crossing first=- last=- load=not-run retries=0 elapsed=0ms budget=4000ms", Line(c));
    }

    [Fact]
    public async Task An_invalid_range_logs_invalid_range()
    {
        var c = new Column();
        Assert.Null(await Request(c).FindGroundAsync(double.NaN, TimeSpan.FromMilliseconds(4000)));
        Assert.StartsWith("FindGroundAsync null: reason=invalid-range ", Line(c));
    }

    [Fact]
    public async Task A_failed_load_logs_load_failed()
    {
        var c = new Column { Override = (_, _) => Refused("NotLoaded"), LoadOk = false, LoadMilliseconds = 7 };
        Assert.Null(await Request(c).FindGroundAsync(timeout: TimeSpan.FromMilliseconds(4000)));
        Assert.Equal("FindGroundAsync null: reason=load-failed first=NotLoaded last=NotLoaded load=failed retries=1 elapsed=7ms budget=4000ms", Line(c));
    }

    [Fact]
    public async Task Persistently_unknown_data_logs_deadline_with_its_retry_count()
    {
        var c = new Column { Override = (_, _) => Refused("NotLoaded") };
        Assert.Null(await Request(c).FindGroundAsync(timeout: TimeSpan.FromMilliseconds(4000)));
        Assert.Equal("FindGroundAsync null: reason=deadline first=NotLoaded last=NotLoaded load=ok retries=401 elapsed=4000ms budget=4000ms", Line(c));
    }

    [Fact]
    public async Task A_persistent_out_of_grid_refusal_logs_refused_with_first_and_last_reasons()
    {
        var c = new Column();
        c.Override = (_, _) => Refused(c.Loads.Count == 0 ? "NotLoaded" : "OutOfGrid");
        Assert.Null(await Request(c).FindGroundAsync(timeout: TimeSpan.FromMilliseconds(4000)));
        Assert.Equal("FindGroundAsync null: reason=refused first=NotLoaded last=OutOfGrid load=ok retries=401 elapsed=4000ms budget=4000ms", Line(c));
    }

    [Fact]
    public async Task A_refusal_that_clears_after_fifty_retries_is_not_reported_as_refused()
    {
        var c = new Column();
        c.Override = (_, _) => c.Ticks < 80 ? Refused(c.Loads.Count == 0 ? "NotLoaded" : "OutOfGrid") : null;
        c.Solids.Add((-200, 800));
        Assert.Equal(800, (await Request(c).FindGroundAsync(timeout: TimeSpan.FromMilliseconds(4000)))!.Value.Y);
        Assert.Empty(c.Lines);
    }

    [Fact]
    public async Task The_callers_deadline_logs_deadline()
    {
        var c = new Column();
        c.Override = (_, _) => c.NowMs < 30 ? Refused("NotLoaded") : null;
        c.Solids.Add((-200, 800));
        Assert.Null(await Request(c).FindGroundAsync(timeout: TimeSpan.FromMilliseconds(25)));
        Assert.Equal("FindGroundAsync null: reason=deadline first=NotLoaded last=NotLoaded load=ok retries=4 elapsed=30ms budget=25ms", Line(c));
    }

    [Fact]
    public async Task An_expired_budget_logs_deadline()
    {
        var c = new Column();
        Assert.Null(await Request(c).FindGroundAsync(timeout: TimeSpan.Zero));
        Assert.Equal("FindGroundAsync null: reason=deadline first=- last=- load=not-run retries=0 elapsed=0ms budget=0ms", Line(c));
    }

    [Fact]
    public async Task No_mod_context_logs_no_mod_context()
    {
        var c = new Column { Override = (_, _) => Refused("NotLoaded"), CanWait = false };
        Assert.Null(await Request(c).FindGroundAsync(timeout: TimeSpan.FromMilliseconds(4000)));
        Assert.StartsWith("FindGroundAsync null: reason=no-mod-context first=NotLoaded last=NotLoaded load=not-run retries=0 ", Line(c));
    }

    // 32.18: a null under an infinite timeout says budget=infinite (and its real reason). Old code: reason=deadline
    // first=- last=- ... budget=0ms, since -1 ms was read as no time at all.
    [Fact]
    public async Task An_infinite_timeouts_null_line_says_its_budget_is_infinite()
    {
        var c = new Column { Override = (_, _) => Refused("NotLoaded"), CanWait = false };
        Assert.Null(await Request(c).FindGroundAsync(timeout: Timeout.InfiniteTimeSpan));
        Assert.Equal("FindGroundAsync null: reason=no-mod-context first=NotLoaded last=NotLoaded load=not-run retries=0 elapsed=0ms budget=infinite", Line(c));
    }

    [Fact]
    public async Task A_query_exception_logs_its_type_only()
    {
        var c = new Column { Override = (_, _) => throw new InvalidOperationException("not a tick at 7684, 1531") };
        Assert.Null(await Request(c).FindGroundAsync(timeout: TimeSpan.FromMilliseconds(4000)));
        Assert.StartsWith("FindGroundAsync null: reason=exception:InvalidOperationException ", Line(c));
        Assert.DoesNotContain("7684", Line(c));
    }

    // The shared finder (MapGroundFinder) that FindGroundAsync and Kiln.Admin's world_ground op run (since 0.2.0-dev.32.17).
    private static Task<MapGroundOutcome> Find(Column c, bool load = true) =>
        MapGroundFinder.FindAsync(new WorldPosition(7684.06, 0, 1531.44), 1500, TimeSpan.FromMilliseconds(4000), c, load, "world_ground");

    [Fact]
    public async Task The_finder_carries_the_rays_hit_with_a_found_surface()
    {
        var c = new Column();
        c.Solids.Add((-200, 1400));
        var o = await Find(c);
        Assert.Equal(1400, o.Ground!.Value.Y);
        Assert.True(o.Resolved);
        Assert.Null(o.NullReason);
        Assert.Equal(2408435457u, o.Hit!.Material);
        Assert.Equal((ushort)0xff1c, o.Hit.Voxel);
        Assert.Empty(c.Lines);
    }

    [Fact]
    public async Task A_read_column_with_no_crossing_is_resolved_without_ground()
    {
        var o = await Find(new Column());
        Assert.Null(o.Ground);
        Assert.Null(o.Hit);
        Assert.True(o.Resolved);
        Assert.Equal("no-crossing", o.NullReason);
    }

    [Fact]
    public async Task Without_load_an_unknown_column_ends_not_loaded_and_loads_nothing()
    {
        var c = new Column { Override = (_, _) => Refused("NotLoaded") };
        c.Solids.Add((-200, 800));
        var o = await Find(c, load: false);
        Assert.Null(o.Ground);
        Assert.False(o.Resolved);
        Assert.Equal("not-loaded", o.NullReason);
        Assert.Empty(c.Loads);
        Assert.Equal(0, c.Ticks);
        Assert.StartsWith("world_ground null: reason=not-loaded first=NotLoaded last=NotLoaded load=not-run retries=0 ", Line(c));
    }

    [Fact]
    public async Task Without_load_a_streamed_column_still_finds_its_ground()
    {
        var c = new Column();
        c.Solids.Add((-200, 800));
        var o = await Find(c, load: false);
        Assert.Equal(800, o.Ground!.Value.Y);
        Assert.True(o.Resolved);
        Assert.Empty(c.Loads);
    }

    [Fact]
    public async Task Without_load_a_budget_limited_search_still_resumes()
    {
        var c = new Column { MaxRaysPerTick = 2 };
        c.Solids.Add((-200, 100));
        var o = await Find(c, load: false);
        Assert.Equal(100, o.Ground!.Value.Y);
        Assert.Empty(c.Loads);
        Assert.True(c.Ticks >= 1);
    }

    [Fact]
    public async Task A_loaded_column_carries_the_hit_found_after_the_load()
    {
        var loaded = false;
        var c = new Column { Override = (p, _) => !loaded && p.Y > 735 ? Refused("NotLoaded") : null };
        c.Solids.Add((-200, 800));
        c.OnLoad = () => loaded = true;
        var o = await Find(c);
        Assert.Equal(800, o.Ground!.Value.Y);
        Assert.Equal(800, o.Hit!.Position.Y);
        Assert.True(o.Resolved);
        Assert.Single(c.Loads);
    }

    [Fact]
    public async Task An_unresolved_end_is_not_resolved()
    {
        var c = new Column { Override = (_, _) => Refused("NotLoaded"), LoadOk = false };
        var o = await Find(c);
        Assert.False(o.Resolved);
        Assert.Equal("load-failed", o.NullReason);
        Assert.StartsWith("world_ground null: reason=load-failed ", Line(c));
    }

    [Fact]
    public async Task A_load_exception_logs_its_type()
    {
        var c = new Column { Override = (_, _) => Refused("NotLoaded"), OnLoad = () => throw new ArgumentException("bad box") };
        Assert.Null(await Request(c).FindGroundAsync(timeout: TimeSpan.FromMilliseconds(4000)));
        Assert.StartsWith("FindGroundAsync null: reason=exception:ArgumentException first=NotLoaded last=NotLoaded load=threw ", Line(c));
    }
}

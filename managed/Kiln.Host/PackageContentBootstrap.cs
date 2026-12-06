// SPDX-License-Identifier: MIT
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.Loader;

namespace Kiln.Host;

/// <summary>File-only preflight before native plugins' on_ready. It never binds a mod, allocates a mod owner or calls mod code.</summary>
internal static unsafe class PackageContentBootstrap
{
    private static ModManager.PreparedPackages? _prepared;
    internal static ModManager.PreparedPackages? TakePrepared() => Interlocked.Exchange(ref _prepared, null);

    [MethodImpl(MethodImplOptions.NoInlining)] // resolve host dependencies before this method's ModManager is JIT-compiled
    internal static void Prepare(IHostServices host, string mods, string data, HostProfile profile, bool pin = false)
    {
        using var manager = new ModManager(host, mods, profile.DataDirectory ?? data, new ModManagerOptions { Profile = profile });
        manager.PreparePackageFiles();
        if (pin) _prepared = manager.TakePackages();
    }

    internal static void Prepare(KilnApi* api)
    {
        // Host.Init installs the regular shared-assembly resolver later. Preflight needs its host siblings now too,
        // including Kiln.Testing, without loading any mod assembly or starting the full host.
        var context = AssemblyLoadContext.GetLoadContext(typeof(PackageContentBootstrap).Assembly) ?? AssemblyLoadContext.Default;
        var directory = Path.GetDirectoryName(typeof(PackageContentBootstrap).Assembly.Location)!;
        Assembly? Resolve(AssemblyLoadContext load, AssemblyName name)
        {
            var path = Path.Combine(directory, name.Name + ".dll");
            return File.Exists(path) ? load.LoadFromAssemblyPath(path) : null;
        }
        context.Resolving += Resolve;
        try
        {
            Prepare(new PreflightHost((nint)api), NativeCalls.Path(api, KilnAbi.PathMods),
                NativeCalls.Path(api, KilnAbi.PathData), HostProfile.Read(api), pin: true);
        }
        finally { context.Resolving -= Resolve; }
    }

    private sealed class PreflightHost(nint pointer) : IHostServices
    {
        public ulong OwnerCreate(string id) => throw new InvalidOperationException("package preflight cannot create mod owners");
        public void OwnerRevoke(ulong owner) => throw new InvalidOperationException("package preflight cannot revoke mod owners");
        public void Log(LogLevel level, string text) => NativeCalls.WithUtf8(text, s =>
        {
            ((KilnApi*)pointer)->Log(0, (int)level, s);
            return 0;
        });
    }
}

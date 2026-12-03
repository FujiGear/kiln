// SPDX-License-Identifier: MIT
using Xunit;

namespace Kiln.Contract.Tests;

public sealed class BuildStartupTests
{
    [Theory]
    [InlineData("build.transactions")]
    [InlineData("build.jobs")]
    public void Build_mechanism_rows_exist_at_startup_without_a_first_api_call(string row)
    {
        var kiln = new IsolatedKiln(["Kiln.Build"]);
        kiln.Step();
        var (state, reason, text) = kiln.Row(row);
        Assert.Equal("Unavailable", state);
        Assert.NotEqual("Unknown", reason);
        Assert.Contains("kiln.build", text);
    }
}

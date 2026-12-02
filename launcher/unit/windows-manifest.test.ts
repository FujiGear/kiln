import { expect, test } from "bun:test";
import { readFileSync } from "node:fs";

// tauri-build 2.7.4's windows-app-manifest.xml. tauri-winres embeds each trimmed line as a space-padded RC string;
// the resource compiler concatenates those strings without newlines. Embedding the formatted XML verbatim changes
// the shipped RT_MANIFEST bytes even though Windows interprets the XML the same way.
const tauriDefault = `<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0">
  <dependency>
    <dependentAssembly>
      <assemblyIdentity
        type="win32"
        name="Microsoft.Windows.Common-Controls"
        version="6.0.0.0"
        processorArchitecture="*"
        publicKeyToken="6595b64144ccf1df"
        language="*"
      />
    </dependentAssembly>
  </dependency>
</assembly>`;

test("the Windows manifest file preserves Tauri's default resource bytes", () => {
  const manifest = readFileSync(new URL("../src-tauri/windows/app.manifest", import.meta.url), "utf8");
  const resource = tauriDefault.split("\n").map(line => ` ${line.trim()} `).join("");
  expect(manifest).toBe(resource);
});

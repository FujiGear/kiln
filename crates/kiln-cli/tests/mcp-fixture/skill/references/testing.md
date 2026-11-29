# Testing

## Hot reload

`kiln deploy --reload` copies the built mod into the server and hot-reloads it there. The mod unloads, its layers come
off, and the new build loads in a second.

```csharp
public sealed class MyMod : Mod
{
    public override void OnLoad() => Log.Info("loaded");
}
```

// SPDX-License-Identifier: MIT
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp.Syntax;
using System.Text.RegularExpressions;

namespace Kiln.Analyzers.Tools;

internal static class ApiScanCompilationErrors
{
    internal static IReadOnlyList<Diagnostic> Read(Compilation compilation) => compilation.GetDiagnostics()
        .Where(d => d.Severity == DiagnosticSeverity.Error && !GeneratedRegexImplementation(compilation, d) &&
                    !GeneratedJsonContextMember(compilation, d)).ToArray();

    // ApiScan does not run the System.Text.Json generator either (Kiln.Chat's ChatLinesJsonContext, 0.2.0-dev.32.11). A
    // partial [JsonSerializable] JsonSerializerContext then lacks what that generator writes: its two overrides and its
    // constructors (CS0534, CS7036 on the declaration), the (options) constructor (CS1729, at most one argument), Default and
    // one JsonTypeInfo property per listed type (CS0117 / CS1061). Exempt only those.
    private static bool GeneratedJsonContextMember(Compilation compilation, Diagnostic diagnostic)
    {
        if (diagnostic.Id is not ("CS0534" or "CS7036" or "CS1729" or "CS0117" or "CS1061") ||
            diagnostic.Location.SourceTree is not { } tree) return false;
        var node = tree.GetRoot().FindNode(diagnostic.Location.SourceSpan, getInnermostNodeForTie: true);
        var model = compilation.GetSemanticModel(tree);
        switch (diagnostic.Id)
        {
            case "CS0534" or "CS7036":
            {
                if (node.FirstAncestorOrSelf<ClassDeclarationSyntax>() is not { } declaration ||
                    model.GetDeclaredSymbol(declaration) is not INamedTypeSymbol declared ||
                    JsonContextTypes(compilation, declared) is null) return false;
                // CS0534 can also name an unrelated abstract member on an intermediate base. Only the JSON base's
                // two generated overrides, and its required constructor argument, are generator omissions.
                var message = diagnostic.GetMessage(System.Globalization.CultureInfo.InvariantCulture);
                if (diagnostic.Id == "CS7036")
                    // Only the declaration's implicit constructor is replaced by the generator. A constructor the
                    // author wrote must supply its own base arguments (including in a partial context).
                    return declaration.ParameterList is null && diagnostic.Location.SourceSpan == declaration.Identifier.Span &&
                           SymbolEqualityComparer.Default.Equals(declared.BaseType,
                               compilation.GetTypeByMetadataName("System.Text.Json.Serialization.JsonSerializerContext")) &&
                           message.Contains("JsonSerializerContext.JsonSerializerContext(", StringComparison.Ordinal);
                return message.Contains("'JsonSerializerContext.GetTypeInfo(", StringComparison.Ordinal) ||
                       message.Contains("'System.Text.Json.Serialization.JsonSerializerContext.GetTypeInfo(", StringComparison.Ordinal) ||
                       message.EndsWith("'JsonSerializerContext.GeneratedSerializerOptions.get'", StringComparison.Ordinal) ||
                       message.EndsWith("'System.Text.Json.Serialization.JsonSerializerContext.GeneratedSerializerOptions.get'", StringComparison.Ordinal);
            }
            case "CS1729":
                if (node.FirstAncestorOrSelf<BaseObjectCreationExpressionSyntax>() is not { } creation ||
                    (creation.ArgumentList?.Arguments.Count ?? 0) > 1 ||
                    (model.GetTypeInfo(creation).Type ?? model.GetTypeInfo(creation).ConvertedType) is not INamedTypeSymbol created ||
                    JsonContextTypes(compilation, created) is null) return false;
                return creation.ArgumentList?.Arguments.FirstOrDefault() is not { } argument ||
                       compilation.GetTypeByMetadataName("System.Text.Json.JsonSerializerOptions") is { } options &&
                       Microsoft.CodeAnalysis.CSharp.CSharpExtensions.ClassifyConversion(model, argument.Expression, options).IsImplicit;
            default:
                if (node.FirstAncestorOrSelf<MemberAccessExpressionSyntax>() is not { } access ||
                    (model.GetTypeInfo(access.Expression).Type ?? model.GetSymbolInfo(access.Expression).Symbol as ITypeSymbol) is not INamedTypeSymbol owner ||
                    JsonContextTypes(compilation, owner) is not { } names) return false;
                var name = access.Name.Identifier.ValueText;
                var staticAccess = model.GetSymbolInfo(access.Expression).Symbol is INamedTypeSymbol;
                return name == "Default" ? staticAccess : !staticAccess && names.Contains(name);
        }
    }

    // The JsonTypeInfo property names a partial [JsonSerializable] JsonSerializerContext's generator writes for its listed
    // types (TypeInfoPropertyName, else a plain named type's name), or null when the type is no such context.
    private static HashSet<string>? JsonContextTypes(Compilation compilation, INamedTypeSymbol type)
    {
        var context = compilation.GetTypeByMetadataName("System.Text.Json.Serialization.JsonSerializerContext");
        var serializable = compilation.GetTypeByMetadataName("System.Text.Json.Serialization.JsonSerializableAttribute");
        if (context == null || serializable == null) return null;
        var derived = false;
        for (var b = type.BaseType; b != null && !derived; b = b.BaseType) derived = SymbolEqualityComparer.Default.Equals(b, context);
        if (!derived || !type.DeclaringSyntaxReferences.Any(r => r.GetSyntax() is ClassDeclarationSyntax c &&
                c.Modifiers.Any(m => m.ValueText == "partial"))) return null;
        var names = new HashSet<string>(StringComparer.Ordinal);
        foreach (var a in type.GetAttributes().Where(a => SymbolEqualityComparer.Default.Equals(a.AttributeClass, serializable)))
        {
            if (a.NamedArguments.FirstOrDefault(n => n.Key == "TypeInfoPropertyName").Value.Value is string named) names.Add(named);
            else if (a.ConstructorArguments is [{ Value: INamedTypeSymbol { IsGenericType: false } listed }]) names.Add(listed.Name);
        }
        return names.Count == 0 ? null : names;
    }

    private static bool GeneratedRegexImplementation(Compilation compilation, Diagnostic diagnostic)
    {
        // ApiScan does not run the regex generator. Exempt only its annotated methods, not every missing partial body.
        if (diagnostic.Id != "CS8795" || diagnostic.Location.SourceTree is not { } tree) return false;
        var method = tree.GetRoot().FindNode(diagnostic.Location.SourceSpan).FirstAncestorOrSelf<MethodDeclarationSyntax>();
        if (method == null || compilation.GetSemanticModel(tree).GetDeclaredSymbol(method) is not IMethodSymbol symbol) return false;
        if (!symbol.IsStatic || symbol.Arity != 0 || symbol.Parameters.Length != 0 ||
            !SymbolEqualityComparer.Default.Equals(symbol.ReturnType, compilation.GetTypeByMetadataName("System.Text.RegularExpressions.Regex"))) return false;
        var attribute = compilation.GetTypeByMetadataName("System.Text.RegularExpressions.GeneratedRegexAttribute");
        var args = symbol.GetAttributes().FirstOrDefault(a => SymbolEqualityComparer.Default.Equals(a.AttributeClass, attribute))?.ConstructorArguments;
        if (args is not { Length: >= 1 and <= 3 } values || values[0].Value is not string pattern) return false;
        // Only the pattern/options/timeout constructors used by these projects are supported. Unknown forms fail closed.
        if (values.Length >= 2 && values[1].Value is not int || values.Length == 3 && values[2].Value is not int) return false;
        var options = values.Length >= 2 ? (RegexOptions)(int)values[1].Value! : RegexOptions.None;
        var timeout = values.Length == 3 ? (int)values[2].Value! : -1;
        try
        {
            _ = new Regex(pattern, options, timeout == -1 ? Regex.InfiniteMatchTimeout : TimeSpan.FromMilliseconds(timeout));
            return true;
        }
        catch (ArgumentException) { return false; }
    }
}

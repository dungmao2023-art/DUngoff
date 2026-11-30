// SPDX-License-Identifier: MPL-2.0
using DocumentFormat.OpenXml;
using DocumentFormat.OpenXml.Packaging;
using DocumentFormat.OpenXml.Validation;
using System.Text.Json;
using System.Security.Cryptography;

const int errorLimit = 10001;
if (args.Length < 1 || args.Length > 2)
{
    Console.Error.WriteLine("Usage: OoxmlValidate <candidate.docx|xlsx|pptx> [baseline file of same type]");
    return 2;
}
try
{
    var candidate = Inspect(args[0]);
    var baseline = args.Length == 2 ? Inspect(args[1]) : new Dictionary<string,int>();
    if (args.Length == 2 && !Path.GetExtension(args[0]).Equals(Path.GetExtension(args[1]),StringComparison.OrdinalIgnoreCase))
        throw new InvalidOperationException("Baseline and candidate must have the same format.");
    var added = candidate.Where(kv => kv.Value > baseline.GetValueOrDefault(kv.Key))
        .ToDictionary(kv => kv.Key, kv => kv.Value - baseline.GetValueOrDefault(kv.Key));
    Console.WriteLine(JsonSerializer.Serialize(new {
        candidateErrors = candidate.Values.Sum(),
        baselineErrors = baseline.Values.Sum(),
        addedErrors = added.Values.Sum(),
        newErrorClasses = added,
        passed = added.Count == 0
    }, new JsonSerializerOptions { WriteIndented = true }));
    return added.Count == 0 ? 0 : 1;
}
catch (Exception ex)
{
    // Do not print document content or paths from parser errors.
    Console.Error.WriteLine("Validation could not complete: " + ex.GetType().Name);
    return 2;
}

static Dictionary<string,int> Inspect(string path)
{
    static string Hash(string p) { using var s=File.OpenRead(p); return Convert.ToHexString(SHA256.HashData(s)); }
    var before = Hash(path);
    Dictionary<string,int> errors = new();
    using (OpenXmlPackage document = Path.GetExtension(path).ToLowerInvariant() switch {
        ".docx" => WordprocessingDocument.Open(path, false),
        ".xlsx" => SpreadsheetDocument.Open(path, false),
        ".pptx" => PresentationDocument.Open(path, false),
        _ => throw new NotSupportedException("Unsupported file extension")
    })
    {
        var validator = new OpenXmlValidator(FileFormatVersions.Microsoft365) { MaxNumberOfErrors = errorLimit };
        int count = 0;
        foreach(var e in validator.Validate(document))
        {
            if (++count >= errorLimit) throw new InvalidDataException("Too many validation errors");
            // IDs and part names distinguish new schema issues without logging
            // paragraph text or custom property values from the input.
            var key = string.Join("|", e.Id, e.ErrorType, e.Part?.Uri?.ToString() ?? "(package)");
            errors[key] = errors.GetValueOrDefault(key) + 1;
        }
    }
    if (!String.Equals(before,Hash(path),StringComparison.Ordinal))
        throw new IOException("Document changed during validation");
    return errors;
}

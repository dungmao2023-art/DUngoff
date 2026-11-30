# Microsoft Open XML SDK validation (MIT)

Developer/QA only. Not a replacement editor or installer dependency. Uses the pinned Microsoft DocumentFormat.OpenXml 3.5.1 package from NuGet. Read-only, local file, source SHA-256 checked. No upload. No source text in the report.

```sh
dotnet run --project tools/ooxml-validate -- candidate.pptx original.pptx
dotnet run --project tools/ooxml-validate -- candidate.docx
```

Exit code 0: no increase in validation errors by error ID and part. 1: new schema errors. 2: validator could not finish. The baseline comparison is not a proof of unchanged content: continue running semantic and visual round-trip tests. Do not reject imported documents merely because they already contain SDK validation errors. Use the same SDK version for both files. This does not measure rendered Morph quality.

Source: https://github.com/dotnet/Open-XML-SDK ; license MIT. Build/test not yet executed in the current environment.

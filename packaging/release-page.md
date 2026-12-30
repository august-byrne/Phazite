{{notes}}

## Install it

Download **{{installer}}** below and open it. You don't need the other files, or admin rights.

Windows warns you before it opens, because Phazite isn't signed yet. Choose **More info**, then **Run anyway**.

> [!IMPORTANT]
> Phazite is pre-alpha. Songs you save now may not open in later versions. Export the ones you want to keep as audio.

[Getting started](https://august-byrne.github.io/phazite-site/guide/getting-started/) takes you from there.

<details>
<summary>Check your download</summary>

Run this in PowerShell from the folder you downloaded to. It prints `True` if the installer is the original.

```powershell
(Get-FileHash .\{{installer}}).Hash -eq '{{sha256}}'
```

</details>

<details>
<summary>Build it yourself</summary>

GitHub's own **Source code** files leave out the libraries Phazite is built with. This gets all of it:

```
git clone --branch v{{version}} --recurse-submodules --shallow-submodules {{repository}}.git
```

[Building Phazite]({{repository}}/blob/v{{version}}/docs/building.md) has the rest.

</details>

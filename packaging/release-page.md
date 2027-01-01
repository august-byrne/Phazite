{{notes}}

## Install it on Windows

Download **{{installer}}** below and open it. You don't need the other files, or admin rights.

Windows warns you before it opens, because Phazite isn't signed yet. Choose **More info**, then **Run anyway**.

## Install it on Linux

Download **{{archive}}** below. It needs a 64-bit (x86-64) system that is no older than Ubuntu 24.04 or Debian 13. Run this in a terminal, in the folder you downloaded it to:

```bash
tar -xf {{archive}}
{{archive-folder}}/install.sh
```

Phazite is then in your applications menu. It didn't need admin rights, and you can delete what you downloaded. To update it, do the same with a later version. To take it away, run `~/.local/lib/phazite/install.sh --uninstall`.

Phazite is new on Linux, and hardly anyone has tried it there yet. [Tell us]({{repository}}/issues) what doesn't work.

> [!IMPORTANT]
> Phazite is pre-alpha. Songs you save now may not open in later versions. Export the ones you want to keep as audio.

[Getting started](https://august-byrne.github.io/phazite-site/guide/getting-started/) takes you from there.

<details>
<summary>Check your download</summary>

On Windows, run this in PowerShell from the folder you downloaded to. It prints `True` if the installer is the original.

```powershell
(Get-FileHash .\{{installer}}).Hash -eq '{{installer-sha256}}'
```

On Linux, run this in a terminal there. It prints `OK` after the file's name if the archive is the original.

```bash
echo '{{archive-sha256}}  {{archive}}' | sha256sum --check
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

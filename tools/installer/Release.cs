using System;
using System.Diagnostics;
using System.IO;
using System.Net;
using System.Runtime.Serialization;
using System.Runtime.Serialization.Json;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;

namespace BWinfoSetup
{
    // No user-supplied URLs, credentials, package scripts or downloaded code execution.
    [DataContract]
    internal sealed class Release
    {
        internal const string Repository = "hasnaina955/BWinfo";
        internal const string Latest = "https://api.github.com/repos/" + Repository + "/releases/latest";
        internal const string Downloads = "https://github.com/" + Repository + "/releases/download/";
        internal const int MaxExe = 128 * 1024 * 1024;
        internal const int MaxSums = 65536;

        [DataMember(IsRequired = true)] public string tag_name { get; set; }
        [DataMember(IsRequired = true)] public bool draft { get; set; }
        [DataMember(IsRequired = true)] public bool prerelease { get; set; }
        [DataMember(IsRequired = true)] public Asset[] assets { get; set; }

        [DataContract]
        internal sealed class Asset
        {
            [DataMember(IsRequired = true)] public string name { get; set; }
            [DataMember(IsRequired = true)] public string browser_download_url { get; set; }
            [DataMember(IsRequired = true)] public string state { get; set; }
            [DataMember(IsRequired = true)] public long size { get; set; }
            [DataMember] public string digest { get; set; }
        }

        internal static Version Stable(string value)
        {
            Version parsed;
            if (!Version.TryParse(value, out parsed) || parsed.Build < 0 || parsed.Revision >= 0 ||
                parsed.ToString() != value || parsed.Major > 65535 || parsed.Minor > 65535 || parsed.Build > 65535)
                throw new InvalidDataException("Expected a stable major.minor.patch version.");
            return parsed;
        }

        internal static Release Read(byte[] data)
        {
            using (var input = new MemoryStream(data))
            {
                var release = (Release)new DataContractJsonSerializer(typeof(Release)).ReadObject(input);
                if (release == null || release.draft || release.prerelease || release.assets == null ||
                    String.IsNullOrEmpty(release.tag_name) || release.tag_name[0] != 'v')
                    throw new InvalidDataException("GitHub did not return a stable BWinfo release.");
                Stable(release.tag_name.Substring(1));
                return release;
            }
        }

        internal Version Number { get { return Stable(tag_name.Substring(1)); } }

        private Asset Find(string name, int limit)
        {
            Asset found = null;
            foreach (Asset item in assets)
            {
                if (item == null || !String.Equals(name, item.name, StringComparison.OrdinalIgnoreCase)) continue;
                if (found != null || item.name != name || item.state != "uploaded" ||
                    item.browser_download_url != Downloads + tag_name + "/" + name ||
                    item.size < 1 || item.size > limit ||
                    !Regex.IsMatch(item.digest ?? "", @"\Asha256:[a-f0-9]{64}\z"))
                    throw new InvalidDataException("Unexpected GitHub metadata for " + name + ".");
                found = item;
            }
            if (found == null) throw new InvalidDataException("Missing release asset " + name + ".");
            return found;
        }

        internal static string Hash(byte[] bytes)
        {
            using (var sha = SHA256.Create())
                return BitConverter.ToString(sha.ComputeHash(bytes)).Replace("-", "").ToLowerInvariant();
        }

        private static byte[] Verified(Asset item, Func<string, int, byte[]> fetch)
        {
            byte[] bytes = fetch(item.browser_download_url, (int)item.size);
            if (bytes.LongLength != item.size || "sha256:" + Hash(bytes) != item.digest)
                throw new InvalidDataException("GitHub length or digest mismatch for " + item.name + ".");
            return bytes;
        }

        internal byte[] Download(Func<string, int, byte[]> fetch)
        {
            Asset exe = Find("bwinfo.exe", MaxExe);
            Asset sums = Find("SHA256SUMS.txt", MaxSums);
            string lines = Encoding.ASCII.GetString(Verified(sums, fetch));
            int matches = 0;
            foreach (string line in lines.Split('\n'))
            {
                string row = line.TrimEnd('\r');
                if (!row.EndsWith("bwinfo.exe", StringComparison.OrdinalIgnoreCase)) continue;
                if (row != exe.digest.Substring(7) + "  bwinfo.exe" || ++matches != 1)
                    throw new InvalidDataException("Ambiguous or inconsistent checksum for bwinfo.exe.");
            }
            if (matches != 1) throw new InvalidDataException("Missing bwinfo.exe checksum.");
            return Verified(exe, fetch);
        }

        internal static bool IsAssetRedirect(Uri uri)
        {
            return uri.Scheme == Uri.UriSchemeHttps && uri.IsDefaultPort && uri.UserInfo == "" &&
                (uri.Host == "release-assets.githubusercontent.com" || uri.Host == "objects.githubusercontent.com");
        }

        internal static byte[] Fetch(string url, int limit)
        {
            Uri target = new Uri(url);
            for (int i = 0; i < 4; i++)
            {
                var request = (HttpWebRequest)WebRequest.Create(target);
                request.AllowAutoRedirect = false;
                request.UserAgent = "BWinfo-Windows-Updater";
                request.Accept = url == Latest ? "application/vnd.github+json" : "application/octet-stream";
                request.Timeout = request.ReadWriteTimeout = 30000;
                using (var response = (HttpWebResponse)request.GetResponse())
                {
                    int code = (int)response.StatusCode;
                    if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308)
                    {
                        if (url == Latest || !Uri.TryCreate(response.Headers["Location"], UriKind.Absolute, out target) ||
                            !IsAssetRedirect(target))
                            throw new InvalidDataException("Unexpected GitHub redirect.");
                        continue;
                    }
                    if (code != 200 || response.ContentLength > limit)
                        throw new InvalidDataException("Unexpected GitHub response or file size.");
                    using (Stream stream = response.GetResponseStream())
                    using (var bytes = new MemoryStream())
                    {
                        byte[] buffer = new byte[65536];
                        int count;
                        while ((count = stream.Read(buffer, 0, buffer.Length)) != 0)
                        {
                            if (bytes.Length + count > limit) throw new InvalidDataException("Response too large.");
                            bytes.Write(buffer, 0, count);
                        }
                        return bytes.ToArray();
                    }
                }
            }
            throw new InvalidDataException("Too many GitHub redirects.");
        }

        internal static Version Inspect(string path)
        {
            using (var file = File.OpenRead(path))
            using (var reader = new BinaryReader(file))
            {
                if (file.Length < 256 || file.Length > MaxExe || reader.ReadUInt16() != 0x5a4d)
                    throw new InvalidDataException("Invalid application image.");
                file.Position = 60;
                int pe = reader.ReadInt32();
                if (pe < 64 || pe > file.Length - 94)
                    throw new InvalidDataException("Invalid PE header.");
                file.Position = pe;
                if (reader.ReadUInt32() != 0x4550 || reader.ReadUInt16() != 0x8664)
                    throw new InvalidDataException("Expected a Windows x64 application.");
                file.Position = pe + 22;
                if ((reader.ReadUInt16() & 0x2002) != 2 || reader.ReadUInt16() != 0x20b)
                    throw new InvalidDataException("Expected a PE32+ executable.");
                file.Position = pe + 24 + 68;
                if (reader.ReadUInt16() != 2) throw new InvalidDataException("Expected a GUI application.");
                FileVersionInfo info = FileVersionInfo.GetVersionInfo(path);
                Version version = Stable(info.ProductVersion);
                if (info.ProductName != "BWinfo" || info.OriginalFilename != "bwinfo.exe" ||
                    info.FileVersion != version + ".0" || info.FileMajorPart != version.Major ||
                    info.FileMinorPart != version.Minor || info.FileBuildPart != version.Build || info.FilePrivatePart != 0)
                    throw new InvalidDataException("Unexpected BWinfo identity or version resource.");
                return version;
            }
        }
    }
}

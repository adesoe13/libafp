#include "libafp/format/ifs.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <unordered_map>

#include "libafp/format/kbin.hpp"
#include "libafp/format/lz.hpp"

namespace afp::format {

namespace {

constexpr std::uint32_t kIfsMagic = 0x6CAD8F89u;

std::array<std::uint8_t, 16> compute_md5(ByteSpan data) {
    static constexpr std::array<std::uint32_t, 64> kK = {
        0xd76aa478u, 0xe8c7b756u, 0x242070dbu, 0xc1bdceeeu,
        0xf57c0fafu, 0x4787c62au, 0xa8304613u, 0xfd469501u,
        0x698098d8u, 0x8b44f7afu, 0xffff5bb1u, 0x895cd7beu,
        0x6b901122u, 0xfd987193u, 0xa679438eu, 0x49b40821u,
        0xf61e2562u, 0xc040b340u, 0x265e5a51u, 0xe9b6c7aau,
        0xd62f105du, 0x02441453u, 0xd8a1e681u, 0xe7d3fbc8u,
        0x21e1cde6u, 0xc33707d6u, 0xf4d50d87u, 0x455a14edu,
        0xa9e3e905u, 0xfcefa3f8u, 0x676f02d9u, 0x8d2a4c8au,
        0xfffa3942u, 0x8771f681u, 0x6d9d6122u, 0xfde5380cu,
        0xa4beea44u, 0x4bdecfa9u, 0xf6bb4b60u, 0xbebfbc70u,
        0x289b7ec6u, 0xeaa127fau, 0xd4ef3085u, 0x04881d05u,
        0xd9d4d039u, 0xe6db99e5u, 0x1fa27cf8u, 0xc4ac5665u,
        0xf4292244u, 0x432aff97u, 0xab9423a7u, 0xfc93a039u,
        0x655b59c3u, 0x8f0ccc92u, 0xffeff47du, 0x85845dd1u,
        0x6fa87e4fu, 0xfe2ce6e0u, 0xa3014314u, 0x4e0811a1u,
        0xf7537e82u, 0xbd3af235u, 0x2ad7d2bbu, 0xeb86d391u,
    };
    static constexpr std::array<unsigned, 64> kShift = {
        7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
        5,  9, 14, 20, 5,  9, 14, 20, 5,  9, 14, 20, 5,  9, 14, 20,
        4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
        6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21,
    };

    auto rotl = [](std::uint32_t x, unsigned s) noexcept -> std::uint32_t {
        return (x << s) | (x >> (32u - s));
    };

    std::uint32_t a0 = 0x67452301u;
    std::uint32_t b0 = 0xefcdab89u;
    std::uint32_t c0 = 0x98badcfeu;
    std::uint32_t d0 = 0x10325476u;

    const std::uint64_t bit_len = static_cast<std::uint64_t>(data.size()) * 8u;
    const std::size_t rem = data.size() % 64u;
    const std::size_t pad_len = (rem < 56u) ? (56u - rem) : (120u - rem);
    std::vector<std::uint8_t> msg;
    msg.reserve(data.size() + pad_len + 8u);
    for (std::byte b : data) {
        msg.push_back(std::to_integer<std::uint8_t>(b));
    }
    msg.push_back(0x80u);
    msg.insert(msg.end(), pad_len - 1u, 0x00u);
    for (unsigned i = 0; i < 8u; ++i) {
        msg.push_back(static_cast<std::uint8_t>((bit_len >> (i * 8u)) & 0xFFu));
    }

    for (std::size_t chunk = 0; chunk < msg.size(); chunk += 64u) {
        std::array<std::uint32_t, 16> m{};
        for (std::size_t i = 0; i < 16u; ++i) {
            const std::size_t o = chunk + i * 4u;
            m[i] = static_cast<std::uint32_t>(msg[o]) |
                   (static_cast<std::uint32_t>(msg[o + 1u]) << 8u) |
                   (static_cast<std::uint32_t>(msg[o + 2u]) << 16u) |
                   (static_cast<std::uint32_t>(msg[o + 3u]) << 24u);
        }

        std::uint32_t A = a0;
        std::uint32_t B = b0;
        std::uint32_t C = c0;
        std::uint32_t D = d0;

        for (std::size_t i = 0; i < 64u; ++i) {
            std::uint32_t F = 0;
            std::size_t g = 0;
            if (i < 16u) {
                F = (B & C) | ((~B) & D);
                g = i;
            } else if (i < 32u) {
                F = (D & B) | ((~D) & C);
                g = (5u * i + 1u) % 16u;
            } else if (i < 48u) {
                F = B ^ C ^ D;
                g = (3u * i + 5u) % 16u;
            } else {
                F = C ^ (B | (~D));
                g = (7u * i) % 16u;
            }
            const std::uint32_t temp = D;
            D = C;
            C = B;
            B = B + rotl(A + F + kK[i] + m[g], kShift[i]);
            A = temp;
        }

        a0 += A;
        b0 += B;
        c0 += C;
        d0 += D;
    }

    std::array<std::uint8_t, 16> digest{};
    const std::array<std::uint32_t, 4> words{a0, b0, c0, d0};
    for (std::size_t i = 0; i < 4u; ++i) {
        digest[i * 4u + 0u] = static_cast<std::uint8_t>((words[i] >> 0u) & 0xFFu);
        digest[i * 4u + 1u] = static_cast<std::uint8_t>((words[i] >> 8u) & 0xFFu);
        digest[i * 4u + 2u] = static_cast<std::uint8_t>((words[i] >> 16u) & 0xFFu);
        digest[i * 4u + 3u] = static_cast<std::uint8_t>((words[i] >> 24u) & 0xFFu);
    }
    return digest;
}

std::string unescape_ifs_name(std::string_view raw) {
    if (raw.empty()) {
        return {};
    }
    std::string s(raw);
    if (s.size() >= 2u && s[0] == '_' && std::isdigit(static_cast<unsigned char>(s[1])) != 0) {
        s.erase(0u, 1u);
    }
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '_' && i + 1u < s.size()) {
            if (s[i + 1u] == 'E') {
                out.push_back('.');
                ++i;
                continue;
            }
            if (s[i + 1u] == '_') {
                out.push_back('_');
                ++i;
                continue;
            }
        }
        out.push_back(s[i]);
    }
    return out;
}

std::string parent_dir(std::string_view path) {
    const std::size_t slash = path.rfind('/');
    if (slash == std::string_view::npos) {
        return {};
    }
    return std::string(path.substr(0u, slash));
}

std::string join_path(std::string_view dir, std::string_view leaf) {
    if (dir.empty()) {
        return std::string(leaf);
    }
    std::string out;
    out.reserve(dir.size() + 1u + leaf.size());
    out.append(dir);
    out.push_back('/');
    out.append(leaf);
    return out;
}

void walk_ifs_nodes(
    const KbinNode& node,
    const std::string& prefix,
    std::uint32_t data_index,
    const std::vector<std::string>& supers,
    std::vector<IfsEntry>& out_entries) {
    for (const KbinNode& child : node.children) {
        if (prefix.empty() && (child.name == "_info_" || child.name == "_super_")) {
            continue;
        }
        const std::string real_name = unescape_ifs_name(child.name);
        const std::string full_path = join_path(prefix, real_name);

        const auto ints = child.as_i32_list();
        const bool is_file = (child.type_id == 30u && ints.size() == 3u) ||
                             (ints.size() == 3u && child.children.size() <= 1u &&
                              (child.children.empty() || child.children[0].name == "i"));

        if (is_file) {
            IfsEntry entry;
            entry.path = full_path;
            entry.raw_path = full_path;
            entry.offset = static_cast<std::uint32_t>(ints[0]) + data_index;
            entry.size = static_cast<std::uint32_t>(ints[1]);
            entry.pack_time = static_cast<std::uint32_t>(ints[2]);

            if (const KbinNode* super_idx = child.find_child("i")) {
                const auto svals = super_idx->as_i32_list();
                if (!svals.empty() && svals[0] > 0 &&
                    static_cast<std::size_t>(svals[0]) < supers.size()) {
                    entry.super_ref = supers[static_cast<std::size_t>(svals[0])];
                }
            }

            out_entries.push_back(std::move(entry));
        } else {
            walk_ifs_nodes(child, full_path, data_index, supers, out_entries);
        }
    }
}

}

std::string md5_hex(ByteSpan data) {
    static constexpr char kHex[] = "0123456789abcdef";
    const auto digest = compute_md5(data);
    std::string out;
    out.reserve(32u);
    for (std::uint8_t b : digest) {
        out.push_back(kHex[(b >> 4u) & 0x0Fu]);
        out.push_back(kHex[b & 0x0Fu]);
    }
    return out;
}

std::string md5_hex(std::string_view text) {
    return md5_hex(ByteSpan{
        reinterpret_cast<const std::byte*>(text.data()),
        text.size(),
    });
}

const IfsEntry* IfsArchive::find_entry(std::string_view logical_path) const noexcept {
    for (const auto& entry : entries) {
        if (entry.path == logical_path || entry.raw_path == logical_path) {
            return &entry;
        }
    }
    return nullptr;
}

Result<IfsArchive> parse_ifs(ByteSpan ifs_data) {
    if (ifs_data.size() < 20u) {
        return Result<IfsArchive>::failure(ErrorCode::UnexpectedEof, "IFS buffer shorter than 20-byte header");
    }

    BinaryReader reader(ifs_data);
    std::uint32_t magic = 0;
    IfsHeader hdr;
    if (!reader.read_u32_be(magic) ||
        !reader.read_u16_be(hdr.version) ||
        !reader.read_u16_be(hdr.version_crc) ||
        !reader.read_u32_be(hdr.pack_time) ||
        !reader.read_u32_be(hdr.unpacked_header_size) ||
        !reader.read_u32_be(hdr.data_index)) {
        return Result<IfsArchive>::failure(ErrorCode::UnexpectedEof, "truncated IFS header");
    }

    if (magic != kIfsMagic) {
        return Result<IfsArchive>::failure(ErrorCode::UnsupportedFormat, "invalid IFS magic");
    }
    if ((hdr.version ^ hdr.version_crc) != 0xFFFFu) {
        return Result<IfsArchive>::failure(ErrorCode::CorruptData, "IFS version CRC mismatch");
    }

    std::size_t manifest_offset = 20u;
    if (hdr.version != 1u) {
        if (ifs_data.size() < 36u) {
            return Result<IfsArchive>::failure(ErrorCode::UnexpectedEof, "truncated IFS MD5 header");
        }
        hdr.has_md5 = true;
        for (std::size_t i = 0; i < 16u; ++i) {
            hdr.md5[i] = std::to_integer<std::uint8_t>(ifs_data[20u + i]);
        }
        manifest_offset = 36u;
    }

    if (hdr.data_index < manifest_offset || hdr.data_index > ifs_data.size()) {
        return Result<IfsArchive>::failure(
            ErrorCode::CorruptData, "IFS data_index out of bounds");
    }

    const ByteSpan manifest_span = ifs_data.subspan(manifest_offset, hdr.data_index - manifest_offset);
    auto manifest_res = parse_kbin_or_xml(manifest_span);
    if (!manifest_res.ok()) {
        return Result<IfsArchive>::failure(
            manifest_res.error.code,
            "failed to parse IFS manifest: " + manifest_res.error.message);
    }

    const KbinNode& root = manifest_res.value->root;
    if (root.name != "imgfs") {
        return Result<IfsArchive>::failure(
            ErrorCode::UnsupportedFormat,
            "unexpected IFS manifest root '" + root.name + "' (expected 'imgfs')");
    }

    IfsArchive archive;
    archive.header = hdr;

    std::vector<std::string> supers;
    supers.emplace_back("__INVALID__");
    for (const KbinNode& child : root.children) {
        if (child.name == "_super_" && !child.string_value.empty()) {
            supers.push_back(child.string_value);
            archive.super_archives.push_back(child.string_value);
        }
    }

    walk_ifs_nodes(root, "", hdr.data_index, supers, archive.entries);

    std::unordered_map<std::string, std::size_t> path_to_idx;
    path_to_idx.reserve(archive.entries.size());
    for (std::size_t i = 0; i < archive.entries.size(); ++i) {
        path_to_idx[archive.entries[i].path] = i;
    }

    const std::size_t initial_count = archive.entries.size();
    for (std::size_t idx = 0; idx < initial_count; ++idx) {
        const IfsEntry entry_copy = archive.entries[idx];
        if (entry_copy.super_ref.has_value()) {
            continue;
        }
        if (entry_copy.offset > ifs_data.size() || entry_copy.size > ifs_data.size() - entry_copy.offset) {
            continue;
        }
        const ByteSpan entry_span = ifs_data.subspan(entry_copy.offset, entry_copy.size);

        const bool is_afplist =
            entry_copy.path == "afplist.xml" ||
            (entry_copy.path.size() > 12u &&
             entry_copy.path.ends_with("/afplist.xml"));

        const bool is_texlist =
            entry_copy.path == "texturelist.xml" ||
            (entry_copy.path.size() > 16u &&
             entry_copy.path.ends_with("/texturelist.xml"));

        if (is_afplist) {
            auto doc_res = parse_kbin_or_xml(entry_span);
            if (!doc_res.ok()) {
                archive.warnings.push_back("failed to parse " + entry_copy.path + ": " + doc_res.error.message);
                continue;
            }
            const KbinNode& afp_root = doc_res.value->root;
            if (afp_root.name != "afplist") {
                continue;
            }
            const std::string afp_dir = parent_dir(entry_copy.path);
            const std::string bsi_dir = join_path(afp_dir, "bsi");
            const std::string geo_dir = join_path(parent_dir(afp_dir), "geo");

            for (const KbinNode& child : afp_root.children) {
                if (child.name != "afp") {
                    continue;
                }
                const auto name_opt = child.attribute("name");
                if (!name_opt.has_value()) {
                    continue;
                }
                const std::string name(*name_opt);
                const std::string hash = md5_hex(name);

                for (const std::string& dir : {afp_dir, bsi_dir}) {
                    const std::string hashed = join_path(dir, hash);
                    if (auto it = path_to_idx.find(hashed); it != path_to_idx.end()) {
                        archive.entries[it->second].path = join_path(dir, name);
                    }
                }

                IfsAfpMetadata meta;
                meta.name = name;
                if (const KbinNode* geo_node = child.find_child("geo")) {
                    const auto geo_ids = geo_node->as_i32_list();
                    for (std::int32_t gid : geo_ids) {
                        if (gid < 0) {
                            continue;
                        }
                        const auto ugid = static_cast<std::uint32_t>(gid);
                        meta.geo_ids.push_back(ugid);
                        const std::string geo_name = name + "_shape" + std::to_string(ugid);
                        const std::string geo_hashed = join_path(geo_dir, md5_hex(geo_name));
                        if (auto it = path_to_idx.find(geo_hashed); it != path_to_idx.end()) {
                            archive.entries[it->second].path = join_path(geo_dir, geo_name);
                        }
                    }
                }
                archive.afp_list.push_back(std::move(meta));
            }
        } else if (is_texlist) {
            auto doc_res = parse_kbin_or_xml(entry_span);
            if (!doc_res.ok()) {
                archive.warnings.push_back("failed to parse " + entry_copy.path + ": " + doc_res.error.message);
                continue;
            }
            const KbinNode& tex_root = doc_res.value->root;
            if (tex_root.name != "texturelist") {
                continue;
            }

            IfsTextureListMetadata tex_meta;
            tex_meta.compress_avslz = (tex_root.attribute("compress") == "avslz");
            const std::string tex_dir = parent_dir(entry_copy.path);

            const auto coordinates = [](const KbinNode& node, std::string_view key) {
                if (const auto* child = node.find_child(key)) return child->as_i32_list();
                KbinNode text;
                if (const auto attr = node.attribute(key)) text.string_value = *attr;
                return text.as_i32_list();
            };
            const auto resolve_texture = [&](std::string_view name) {
                auto path = join_path(tex_dir, name);
                auto it = path_to_idx.find(join_path(tex_dir, md5_hex(name)));
                if (it == path_to_idx.end()) it = path_to_idx.find(path);
                if (it != path_to_idx.end()) {
                    auto& entry = archive.entries[it->second];
                    entry.path = path;
                    entry.is_avslz_compressed = tex_meta.compress_avslz;
                }
                return path;
            };

            for (const KbinNode& tex_node : tex_root.children) {
                if (tex_node.name != "texture") {
                    continue;
                }
                IfsTextureCanvasMetadata canvas;
                if (auto v = tex_node.attribute("format")) canvas.format = std::string(*v);
                if (auto v = tex_node.attribute("filter")) canvas.filter = std::string(*v);
                if (auto v = tex_node.attribute("min_filter")) canvas.filter = std::string(*v);
                if (const auto name = tex_node.attribute("name")) {
                    canvas.path = resolve_texture(*name);
                }
                const auto size = coordinates(tex_node, "size");
                if (size.size() == 2) canvas.size = {size[0], size[1]};
                if (auto v = tex_node.attribute("wrap_s")) canvas.wrap_s = std::string(*v);
                if (auto v = tex_node.attribute("wrap_t")) canvas.wrap_t = std::string(*v);

                for (const KbinNode& img_node : tex_node.children) {
                    if (img_node.name != "image") {
                        continue;
                    }
                    const auto raw_name = img_node.attribute("name");
                    if (!raw_name.has_value()) {
                        continue;
                    }
                    std::string clean_name(*raw_name);
                    if (const std::size_t sp = clean_name.find(' '); sp != std::string::npos) {
                        clean_name.resize(sp);
                    }

                    IfsTextureImageMetadata img_meta;
                    img_meta.path = resolve_texture(clean_name);
                    img_meta.name = std::move(clean_name);
                    const auto img = coordinates(img_node, "imgrect");
                    const auto uv = coordinates(img_node, "uvrect");
                    if (img.size() == 4) {
                        img_meta.has_imgrect = true;
                        std::copy(img.begin(), img.end(), img_meta.imgrect_2x.begin());
                    }
                    if (uv.size() == 4) {
                        img_meta.has_uvrect = true;
                        std::copy(uv.begin(), uv.end(), img_meta.uvrect_2x.begin());
                    }
                    canvas.images.push_back(std::move(img_meta));
                }
                tex_meta.canvases.push_back(std::move(canvas));
            }

            archive.texture_list = std::move(tex_meta);
        }
    }

    return Result<IfsArchive>::success(std::move(archive));
}

Result<std::vector<std::byte>> extract_ifs_entry(
    ByteSpan ifs_data,
    const IfsEntry& entry,
    bool auto_decompress) {
    if (entry.super_ref.has_value()) {
        return Result<std::vector<std::byte>>::failure(
            ErrorCode::UnsupportedFormat,
            "IFS entry '" + entry.path + "' references external _super_ archive '" + *entry.super_ref + "'");
    }
    if (entry.offset > ifs_data.size() || entry.size > ifs_data.size() - entry.offset) {
        return Result<std::vector<std::byte>>::failure(
            ErrorCode::UnexpectedEof,
            "IFS entry '" + entry.path + "' range exceeds archive bounds");
    }

    const ByteSpan raw = ifs_data.subspan(entry.offset, entry.size);
    if (auto_decompress && entry.is_avslz_compressed) {
        return decompress_avslz_framed(raw, true);
    }

    std::vector<std::byte> out(raw.begin(), raw.end());
    return Result<std::vector<std::byte>>::success(std::move(out));
}

}

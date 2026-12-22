//! Parallel in-place BKTR update RomFS merger + 6-level IVFC SHA-256 verifier.
//!
//! Reads directly from the base NSP/XCI and update NSP without copying the 14.5 GB base NCA to disk,
//! decrypts AES-CTR + verifies IVFC levels 0..5 in parallel across CPU cores via rayon, and computes
//! the final romfs.bin SHA-256 on the fly in a single pass.

use crate::romfs::{index_romfs, RomfsFileEntry};
use crate::switch::{
    common_tickets, container_entries, load_keys, nca_ctr_key, nca_inventory, read_exact_at,
    select_program_nca, u32_le, u64_le, verify_fs_header_hash,
};
use aes::cipher::{KeyIvInit, StreamCipher, StreamCipherSeek};
use rayon::prelude::*;
use serde::Serialize;
use sha2::{Digest, Sha256};
use std::fs::{self, File};
use std::io::{BufWriter, Write};
use std::path::Path;
use std::time::Instant;

type Aes128Ctr = ctr::Ctr128BE<aes::Aes128>;

#[derive(Debug, Serialize)]
pub struct MergeSummary {
    pub status: &'static str,
    pub files: usize,
    pub sha256: String,
    pub romfs_size: u64,
}

#[derive(Debug, Serialize)]
struct IndexReport {
    status: &'static str,
    romfs_size: u64,
    romfs_sha256: String,
    files: Vec<RomfsFileEntry>,
    integrity: &'static str,
}

#[derive(Debug, Clone, Copy)]
struct IvfcLevel {
    offset: u64,
    size: u64,
    block_size: usize,
}

#[derive(Debug, Clone, Copy)]
struct RelocEntry {
    virt_offset: u64,
    phys_offset: u64,
    is_patch: bool,
}

#[derive(Debug, Clone, Copy)]
struct SubsecEntry {
    offset: u64,
    ctr_val: u32,
}

struct BktrContext {
    base_file: File,
    base_nca_off: u64,
    base_sec_off: u64,
    base_sec_size: u64,
    base_key: [u8; 16],
    base_ctr_upper: [u8; 8], // fs[0x140..0x148] reversed

    upd_file: File,
    upd_nca_off: u64,
    upd_sec_off: u64,
    upd_sec_size: u64,
    upd_key: [u8; 16],
    upd_ctr_upper: [u8; 8], // fs[0x140..0x148] reversed

    relocs: Vec<RelocEntry>,
    reloc_total_size: u64,
    subsecs: Vec<SubsecEntry>,
}

fn reverse_8(src: &[u8]) -> [u8; 8] {
    let mut out = [0u8; 8];
    for i in 0..8 {
        out[i] = src[7 - i];
    }
    out
}

fn decrypt_ctr_range(
    file: &File,
    nca_off: u64,
    abs_in_nca: u64,
    key: &[u8; 16],
    ctr_upper: &[u8; 8],
    out: &mut [u8],
) -> Result<(), String> {
    read_exact_at(file, nca_off + abs_in_nca, out)?;
    let aligned = abs_in_nca & !15;
    let skip = (abs_in_nca - aligned) as usize;
    let mut iv = [0u8; 16];
    iv[0..8].copy_from_slice(ctr_upper);
    iv[8..16].copy_from_slice(&(aligned >> 4).to_be_bytes());
    let mut cipher = Aes128Ctr::new(key.into(), &iv.into());
    if skip != 0 {
        cipher.seek(skip as u64);
    }
    cipher.apply_keystream(out);
    Ok(())
}

fn parse_reloc_table(data: &[u8]) -> Result<(Vec<RelocEntry>, u64), String> {
    if data.len() < 16 {
        return Err("Truncated BKTR relocation header".into());
    }
    let bucket_count = u32_le(data, 4) as usize;
    let total_size = u64_le(data, 8);
    let mut entries = Vec::new();
    for b in 0..bucket_count {
        let base = 0x4000 * (b + 1);
        if base + 16 > data.len() {
            return Err("Truncated BKTR relocation bucket".into());
        }
        let count = u32_le(data, base + 4) as usize;
        for i in 0..count {
            let e = base + 16 + i * 20;
            if e + 20 > data.len() {
                return Err("Truncated BKTR relocation entry".into());
            }
            entries.push(RelocEntry {
                virt_offset: u64_le(data, e),
                phys_offset: u64_le(data, e + 8),
                is_patch: u32_le(data, e + 16) != 0,
            });
        }
    }
    if entries.is_empty() {
        return Err("Empty BKTR relocation table".into());
    }
    Ok((entries, total_size))
}

fn parse_subsec_table(data: &[u8]) -> Result<Vec<SubsecEntry>, String> {
    if data.len() < 16 {
        return Err("Truncated BKTR subsection header".into());
    }
    let bucket_count = u32_le(data, 4) as usize;
    let mut entries = Vec::new();
    for b in 0..bucket_count {
        let base = 0x4000 * (b + 1);
        if base + 16 > data.len() {
            return Err("Truncated BKTR subsection bucket".into());
        }
        let count = u32_le(data, base + 4) as usize;
        for i in 0..count {
            let e = base + 16 + i * 16;
            if e + 16 > data.len() {
                return Err("Truncated BKTR subsection entry".into());
            }
            entries.push(SubsecEntry {
                offset: u64_le(data, e),
                ctr_val: u32_le(data, e + 12),
            });
        }
    }
    if entries.is_empty() {
        return Err("Empty BKTR subsection table".into());
    }
    Ok(entries)
}

impl BktrContext {
    /// Read a contiguous range from the virtual merged BKTR section into `out`.
    fn read_virtual(&self, mut virt: u64, mut out: &mut [u8]) -> Result<(), String> {
        while !out.is_empty() {
            // Find relocation entry covering `virt`
            let idx = match self.relocs.binary_search_by_key(&virt, |e| e.virt_offset) {
                Ok(i) => i,
                Err(0) => return Err(format!("BKTR virtual offset {virt:#x} before first entry")),
                Err(i) => i - 1,
            };
            let entry = self.relocs[idx];
            let next_virt = if idx + 1 < self.relocs.len() {
                self.relocs[idx + 1].virt_offset
            } else {
                self.reloc_total_size
            };
            let avail = next_virt
                .checked_sub(virt)
                .ok_or("BKTR relocation table out of order")?;
            if avail == 0 {
                return Err("Zero-length BKTR relocation span".into());
            }
            let take = (out.len() as u64).min(avail) as usize;
            let phys = entry.phys_offset + (virt - entry.virt_offset);

            if !entry.is_patch {
                if phys + take as u64 > self.base_sec_size {
                    return Err("BKTR base read out of section bounds".into());
                }
                decrypt_ctr_range(
                    &self.base_file,
                    self.base_nca_off,
                    self.base_sec_off + phys,
                    &self.base_key,
                    &self.base_ctr_upper,
                    &mut out[..take],
                )?;
            } else {
                self.read_update_patch(phys, &mut out[..take])?;
            }

            virt += take as u64;
            out = &mut out[take..];
        }
        Ok(())
    }

    /// Read from the update NCA's BKTR section using subsection CTR values.
    fn read_update_patch(&self, mut phys: u64, mut out: &mut [u8]) -> Result<(), String> {
        while !out.is_empty() {
            let idx = match self.subsecs.binary_search_by_key(&phys, |e| e.offset) {
                Ok(i) => i,
                Err(0) => return Err(format!("BKTR subsection offset {phys:#x} before first entry")),
                Err(i) => i - 1,
            };
            let sub = self.subsecs[idx];
            let next_off = if idx + 1 < self.subsecs.len() {
                self.subsecs[idx + 1].offset
            } else {
                self.upd_sec_size
            };
            let avail = next_off
                .checked_sub(phys)
                .ok_or("BKTR subsection table out of order")?;
            let take = (out.len() as u64).min(avail) as usize;
            if phys + take as u64 > self.upd_sec_size {
                return Err("BKTR patch read out of section bounds".into());
            }
            let mut ctr_upper = self.upd_ctr_upper;
            ctr_upper[4..8].copy_from_slice(&sub.ctr_val.to_be_bytes());
            decrypt_ctr_range(
                &self.upd_file,
                self.upd_nca_off,
                self.upd_sec_off + phys,
                &self.upd_key,
                &ctr_upper,
                &mut out[..take],
            )?;
            phys += take as u64;
            out = &mut out[take..];
        }
        Ok(())
    }
}

pub fn merge_update_romfs(
    base_path: &Path,
    update_path: &Path,
    keys_path: &Path,
    output_dir: &Path,
    progress: bool,
) -> Result<MergeSummary, String> {
    if output_dir.exists() {
        fs::remove_dir_all(output_dir).map_err(|e| format!("remove old output: {e}"))?;
    }
    let keys = load_keys(keys_path)?;

    let base_file = File::open(base_path).map_err(|e| format!("open base: {e}"))?;
    let base_size = base_file.metadata().map_err(|e| e.to_string())?.len();
    let (_, base_entries) = container_entries(&base_file, base_size)?;
    let mut tickets = common_tickets(&base_file, &base_entries)?;
    let base_nca = select_program_nca(nca_inventory(&base_file, &base_entries, &keys)?, false)?;

    let upd_file = File::open(update_path).map_err(|e| format!("open update: {e}"))?;
    let upd_size = upd_file.metadata().map_err(|e| e.to_string())?.len();
    let (upd_kind, upd_entries) = container_entries(&upd_file, upd_size)?;
    if upd_kind != "nsp" {
        return Err("Update must be an NSP".into());
    }
    for (r, k) in common_tickets(&upd_file, &upd_entries)? {
        if let Some(prev) = tickets.get(&r) {
            if prev != &k {
                return Err("Conflicting common tickets".into());
            }
        }
        tickets.insert(r, k);
    }
    let upd_nca = select_program_nca(nca_inventory(&upd_file, &upd_entries, &keys)?, true)?;

    let base_key = nca_ctr_key(&base_nca.hdr, &keys, &tickets)?;
    let upd_key = nca_ctr_key(&upd_nca.hdr, &keys, &tickets)?;

    // Locate base RomFS section (crypto_type == 3, fs_type == 0, hash_type == 3)
    let base_sec_idx = (0..4)
        .find(|&i| {
            let start = u32_le(&base_nca.hdr, 0x240 + i * 16);
            start != 0 && &base_nca.hdr[0x400 + i * 512 + 2..0x400 + i * 512 + 5] == &[0, 3, 3]
        })
        .ok_or("No RomFS section in base Program NCA")?;
    verify_fs_header_hash(&base_nca.hdr, base_sec_idx)?;
    let base_sec_start = u32_le(&base_nca.hdr, 0x240 + base_sec_idx * 16) as u64 * 512;
    let base_sec_end = u32_le(&base_nca.hdr, 0x244 + base_sec_idx * 16) as u64 * 512;
    let base_fs = &base_nca.hdr[0x400 + base_sec_idx * 512..0x600 + base_sec_idx * 512];

    // Locate update BKTR section (crypto_type == 4)
    let upd_sec_idx = (0..4)
        .find(|&i| upd_nca.hdr[0x400 + i * 512 + 4] == 4)
        .ok_or("Expected one BKTR section in update Program NCA")?;
    verify_fs_header_hash(&upd_nca.hdr, upd_sec_idx)?;
    let upd_sec_start = u32_le(&upd_nca.hdr, 0x240 + upd_sec_idx * 16) as u64 * 512;
    let upd_sec_end = u32_le(&upd_nca.hdr, 0x244 + upd_sec_idx * 16) as u64 * 512;
    let upd_fs = &upd_nca.hdr[0x400 + upd_sec_idx * 512..0x600 + upd_sec_idx * 512];

    // Parse IVFC header from update FS header
    if &upd_fs[8..12] != b"IVFC"
        || u32_le(upd_fs, 12) != 0x20000
        || u32_le(upd_fs, 16) != 32
        || u32_le(upd_fs, 20) != 7
    {
        return Err("Unsupported IVFC layout in BKTR section".into());
    }
    let mut levels = [IvfcLevel {
        offset: 0,
        size: 0,
        block_size: 0,
    }; 6];
    for j in 0..6 {
        let off = u64_le(upd_fs, 0x18 + j * 24);
        let sz = u64_le(upd_fs, 0x20 + j * 24);
        let power = u32_le(upd_fs, 0x28 + j * 24);
        let reserved = u32_le(upd_fs, 0x2c + j * 24);
        if !(12..=24).contains(&power) || reserved != 0 {
            return Err("Invalid IVFC block size".into());
        }
        levels[j] = IvfcLevel {
            offset: off,
            size: sz,
            block_size: 1usize << power,
        };
    }
    let master_hash = upd_fs[0xc8..0xe8].to_vec();

    // Parse BKTR relocation & subsection headers (at upd_fs[0x100..] and upd_fs[0x120..])
    if &upd_fs[0x110..0x114] != b"BKTR" || &upd_fs[0x130..0x134] != b"BKTR" {
        return Err("Missing BKTR magic in update FS header".into());
    }
    let reloc_off = u64_le(upd_fs, 0x100);
    let reloc_size = u64_le(upd_fs, 0x108) as usize;
    let subsec_off = u64_le(upd_fs, 0x120);
    let subsec_size = u64_le(upd_fs, 0x128) as usize;
    let upd_ctr_upper = reverse_8(&upd_fs[0x140..0x148]);

    let mut reloc_raw = vec![0u8; reloc_size];
    decrypt_ctr_range(
        &upd_file,
        upd_nca.offset,
        upd_sec_start + reloc_off,
        &upd_key,
        &upd_ctr_upper,
        &mut reloc_raw,
    )?;
    let (relocs, reloc_total_size) = parse_reloc_table(&reloc_raw)?;

    let mut subsec_raw = vec![0u8; subsec_size];
    decrypt_ctr_range(
        &upd_file,
        upd_nca.offset,
        upd_sec_start + subsec_off,
        &upd_key,
        &upd_ctr_upper,
        &mut subsec_raw,
    )?;
    let subsecs = parse_subsec_table(&subsec_raw)?;

    let ctx = BktrContext {
        base_file,
        base_nca_off: base_nca.offset,
        base_sec_off: base_sec_start,
        base_sec_size: base_sec_end - base_sec_start,
        base_key,
        base_ctr_upper: reverse_8(&base_fs[0x140..0x148]),
        upd_file,
        upd_nca_off: upd_nca.offset,
        upd_sec_off: upd_sec_start,
        upd_sec_size: upd_sec_end - upd_sec_start,
        upd_key,
        upd_ctr_upper,
        relocs,
        reloc_total_size,
        subsecs,
    };

    // Verify IVFC levels 0..4 in memory (parallel SHA-256 verification via rayon)
    let mut parent = master_hash;
    for lvl_idx in 0..5 {
        let lvl = levels[lvl_idx];
        let num_blocks = ((lvl.size as usize) + lvl.block_size - 1) / lvl.block_size;
        if parent.len() < num_blocks * 32 {
            return Err(format!("IVFC parent too small for level {lvl_idx}"));
        }
        let mut buf = vec![0u8; lvl.size as usize];
        // Parallel read for large level 4 (~28 MiB)
        let stripe = (lvl.block_size * 64).max(1 << 20);
        buf.par_chunks_mut(stripe)
            .enumerate()
            .try_for_each(|(si, chunk)| {
                let off = lvl.offset + (si * stripe) as u64;
                ctx.read_virtual(off, chunk)
            })?;
        // Parallel SHA-256 verification
        (0..num_blocks).into_par_iter().try_for_each(|bi| {
            let start = bi * lvl.block_size;
            let end = (start + lvl.block_size).min(buf.len());
            let mut h = Sha256::new();
            h.update(&buf[start..end]);
            if end - start < lvl.block_size {
                h.update(&vec![0u8; lvl.block_size - (end - start)]);
            }
            let digest = h.finalize();
            if digest.as_slice() != &parent[bi * 32..(bi + 1) * 32] {
                return Err(format!("IVFC level {lvl_idx} block {bi} failed"));
            }
            Ok(())
        })?;
        parent = buf;
    }

    // Stream Level 5 (romfs.bin) in parallel batches, verifying against Level 4 + hashing on the fly
    let lvl5 = levels[5];
    let romfs_size = lvl5.size;
    let block_size = lvl5.block_size;
    let total_blocks = ((romfs_size + block_size as u64 - 1) / block_size as u64) as usize;
    if parent.len() < total_blocks * 32 {
        return Err("IVFC level 4 too small for level 5".into());
    }

    let parent_dir = output_dir.parent().ok_or("Invalid output directory")?;
    fs::create_dir_all(parent_dir).map_err(|e| format!("mkdir parent: {e}"))?;
    let tmp_dir = parent_dir.join(format!(
        ".xcx-builder-romfs-{}",
        std::process::id()
    ));
    if tmp_dir.exists() {
        let _ = fs::remove_dir_all(&tmp_dir);
    }
    fs::create_dir_all(&tmp_dir).map_err(|e| format!("mkdir temp: {e}"))?;

    let image_path = tmp_dir.join("romfs.bin");
    let out_file = File::create(&image_path).map_err(|e| format!("create romfs.bin: {e}"))?;
    let mut writer = BufWriter::with_capacity(16 * 1024 * 1024, out_file);
    let mut romfs_hasher = Sha256::new();

    // Batch = 32 MiB (multiple of block_size), processed across rayon workers in 2 MiB stripes
    let batch_size: usize = ((32 * 1024 * 1024) / block_size).max(1) * block_size;
    let stripe_size: usize = ((2 * 1024 * 1024) / block_size).max(1) * block_size;
    let mut batch_buf = vec![0u8; batch_size];
    let mut written: u64 = 0;
    let mut last_emit = Instant::now();

    if progress {
        eprintln!("{{\"event\":\"progress\",\"done\":0,\"total\":{romfs_size}}}");
    }

    while written < romfs_size {
        let take = ((romfs_size - written) as usize).min(batch_size);
        let active = &mut batch_buf[..take];
        let base_block_idx = (written / block_size as u64) as usize;
        let base_virt = lvl5.offset + written;

        active
            .par_chunks_mut(stripe_size)
            .enumerate()
            .try_for_each(|(si, stripe)| {
                let s_off = (si * stripe_size) as u64;
                ctx.read_virtual(base_virt + s_off, stripe)?;
                let first_blk = base_block_idx + (si * stripe_size) / block_size;
                let n_blks = (stripe.len() + block_size - 1) / block_size;
                for b in 0..n_blks {
                    let b_start = b * block_size;
                    let b_end = (b_start + block_size).min(stripe.len());
                    let mut h = Sha256::new();
                    h.update(&stripe[b_start..b_end]);
                    if b_end - b_start < block_size {
                        h.update(&vec![0u8; block_size - (b_end - b_start)]);
                    }
                    let d = h.finalize();
                    let blk_idx = first_blk + b;
                    if d.as_slice() != &parent[blk_idx * 32..(blk_idx + 1) * 32] {
                        return Err(format!("IVFC level 5 block {blk_idx} failed"));
                    }
                }
                Ok(())
            })?;

        writer
            .write_all(active)
            .map_err(|e| format!("write romfs.bin: {e}"))?;
        romfs_hasher.update(active);
        written += take as u64;

        if progress && last_emit.elapsed().as_millis() >= 250 {
            eprintln!("{{\"event\":\"progress\",\"done\":{written},\"total\":{romfs_size}}}");
            last_emit = Instant::now();
        }
    }
    writer.flush().map_err(|e| format!("flush romfs.bin: {e}"))?;
    drop(writer);

    if progress {
        eprintln!("{{\"event\":\"progress\",\"done\":{romfs_size},\"total\":{romfs_size}}}");
    }

    let digest_hex: String = romfs_hasher
        .finalize()
        .iter()
        .map(|b| format!("{b:02x}"))
        .collect();

    let files = index_romfs(&image_path)?;
    let file_count = files.len();
    let report = IndexReport {
        status: "pass",
        romfs_size,
        romfs_sha256: digest_hex.clone(),
        files,
        integrity: "BKTR merge; all six IVFC levels verified",
    };
    let report_json =
        serde_json::to_string_pretty(&report).map_err(|e| format!("serialize index.json: {e}"))?;
    fs::write(tmp_dir.join("index.json"), format!("{report_json}\n"))
        .map_err(|e| format!("write index.json: {e}"))?;

    fs::rename(&tmp_dir, output_dir).map_err(|e| format!("rename romfs dir: {e}"))?;

    Ok(MergeSummary {
        status: "pass",
        files: file_count,
        sha256: digest_hex,
        romfs_size,
    })
}

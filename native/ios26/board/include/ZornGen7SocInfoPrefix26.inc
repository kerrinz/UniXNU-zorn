/* SPDX-License-Identifier: GPL-2.0-only */
namespace ZornGen7Stock26 {
struct SocInfoPrefix {
	uint32_t fmt;
	uint32_t id;
	uint32_t ver;
	char build_id[32];
	/* Version 2 */
	uint32_t raw_id;
	uint32_t raw_ver;
	/* Version 3 */
	uint32_t hw_plat;
	/* Version 4 */
	uint32_t plat_ver;
	/* Version 5 */
	uint32_t accessory_chip;
	/* Version 6 */
	uint32_t hw_plat_subtype;
	/* Version 7 */
	uint32_t pmic_model;
	uint32_t pmic_die_rev;
	/* Version 8 */
	uint32_t pmic_model_1;
	uint32_t pmic_die_rev_1;
	uint32_t pmic_model_2;
	uint32_t pmic_die_rev_2;
	/* Version 9 */
	uint32_t foundry_id;
	/* Version 10 */
	uint32_t serial_num;
	/* Version 11 */
	uint32_t num_pmics;
	uint32_t pmic_array_offset;
	/* Version 12 */
	uint32_t chip_family;
	uint32_t raw_device_family;
	uint32_t raw_device_num;
	/* Version 13 */
	uint32_t nproduct_id;
	char chip_id[32];
	/* Version 14 */
	uint32_t num_clusters;
	uint32_t ncluster_array_offset;
	uint32_t num_subset_parts;
	uint32_t nsubset_parts_array_offset;
	/* Version 15 */
	uint32_t nmodem_supported;
	/* Version 16 */
	uint32_t  feature_code;
	uint32_t  pcode;
	uint32_t  npartnamemap_offset;
	uint32_t  nnum_partname_mapping;
	};
static_assert(offsetof(SocInfoPrefix,feature_code)==176 && offsetof(SocInfoPrefix,pcode)==180 && sizeof(SocInfoPrefix)==192,"Actual MiCode socinfo v16 prefix");
constexpr size_t socInfoConsumedBytes=offsetof(SocInfoPrefix,pcode)+sizeof(uint32_t);
}

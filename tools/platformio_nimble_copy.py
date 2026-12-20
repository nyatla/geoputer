"""Apply the Geoputer integration changes to NimBLE-Arduino 2.5.1."""
from pathlib import Path

Import("env")

copy_declaration = """    // The sink copies into caller-owned storage and must not retain data.
    bool copyValueTo(void* destination, bool (*copy)(void*, const uint8_t*, size_t)) const;

"""
copy_definition = """bool NimBLEAttValue::copyValueTo(void* destination, bool (*copy)(void*, const uint8_t*, size_t)) const {
    ble_npl_hw_enter_critical();
    const bool copied = copy(destination, m_attr_value, m_attr_len);
    ble_npl_hw_exit_critical(0);
    return copied;
}

"""
copy_wrapper = """    // The synchronous sink runs under the same critical section as getValue's copy.
    // It must be bounded, must not allocate or block, and must not retain data.
    template <class Copy>
    bool copyValueTo(Copy copy) const {
        return m_value.copyValueTo(&copy, [](void* destination, const uint8_t* data, size_t size) {
            return (*static_cast<Copy*>(destination))(data, size);
        });
    }
"""
pairing_declaration = "extern bool geoputer_ble_accept_pair_request(uint16_t conn_handle);\n\n"
pairing_anchor = """        rc = ble_sm_chk_repeat_pairing(conn_handle, proc_flags, key_size);
        if (rc != 0) {
            /* The app indicated that the pairing request should be ignored. */
            res->app_status = rc;
            res->execute = 0;
        }"""
pairing_policy = """ else if (!geoputer_ble_accept_pair_request(conn_handle)) {
            res->sm_err = BLE_SM_ERR_PAIR_NOT_SUPP;
            res->app_status = BLE_HS_SM_US_ERR(BLE_SM_ERR_PAIR_NOT_SUPP);
            res->execute = 0;
        }"""

edits = (
    ("NimBLEAttValue.h", "    const NimBLEAttValue& getValue(time_t* timestamp = nullptr) const {",
     copy_declaration, ""),
    ("NimBLEAttValue.cpp", "// Set the value of the attribute.", copy_definition, ""),
    ("NimBLEValueAttribute.h", "    NimBLEAttValue getValue() const { return m_value; }\n",
     "", "\n" + copy_wrapper),
    ("nimble/nimble/host/src/ble_sm.c", "static ble_sm_rx_fn ble_sm_pair_req_rx;",
     pairing_declaration, ""),
    ("nimble/nimble/host/src/ble_sm.c", pairing_anchor, "", pairing_policy),
)
def patch_dependency(source):
    changes = {}
    for filename, anchor, before, after in edits:
        path = source / filename
        original = changes[path] if path in changes else path.read_text(encoding="utf-8")
        patched = before + anchor + after
        if patched in original:
            continue
        if original.count(anchor) != 1:
            raise RuntimeError(f"NimBLE-Arduino patch no longer matches {path}")
        changes[path] = original.replace(anchor, patched, 1)

    for path, patched in changes.items():
        path.write_text(patched, encoding="utf-8")


if not env.IsCleanTarget():
    dependencies = Path(env.subst("$PROJECT_LIBDEPS_DIR/$PIOENV"))
    patch_dependency(dependencies / "NimBLE-Arduino" / "src")

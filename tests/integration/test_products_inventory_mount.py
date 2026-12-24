"""``ProductsModel.mount_inventory``: the products tree reads Speasy's inventory store in place.

Nodes are created when a view or ``ProductsModel.node`` asks for them. What they show follows the rules SciQLop
applied when it copied Speasy's tree: labels are product paths, saved in templates, so they must not move.
"""
import gc
import math
import subprocess
import sys
import tempfile
import threading
import uuid

import pytest
from PySide6.QtCore import QCoreApplication, QModelIndex, QPersistentModelIndex, Qt
from PySide6.QtGui import QIcon, QPixmap
from PySide6.QtTest import QAbstractItemModelTester

from SciQLopPlots import Icons, ParameterType, ProductsModel, ProductsModelNode, ProductsModelNodeType

store = pytest.importorskip("speasy_inventory_store")

FOLDER, DATASET, PRODUCT = "SpeasyIndex", "DatasetIndex", "ParameterIndex"


def _flush(n=10):
    for _ in range(n):
        QCoreApplication.processEvents()


class Archive:
    """Builds one provider's tree: ``add`` returns the row, to add below it."""

    def __init__(self, provider):
        self.provider = provider
        self.store = store.NativeStore()
        self.root = self.store.add(None, "", provider, FOLDER, provider, provider, None)

    def add(self, parent, key, kind=FOLDER, uid=None, name=None, **meta):
        return self.store.add(parent, key, name or key, kind, self.provider, uid or key, meta)

    def finish(self):
        self.store.finish()
        return self.store


def _archive(provider="cda", products=("bx", "by")):
    a = Archive(provider)
    mission = a.add(a.root, "ACE", desc="Advanced Composition Explorer")
    dataset = a.add(mission, "AC_H0", DATASET, description="16 s field")
    for p in products:
        a.add(dataset, p, PRODUCT, uid=f"AC_H0/{p}", UNITS="nT")
    return a


@pytest.fixture
def mounted(qtbot):
    """(inventory, mount path); unmounted at the end: the model is one per process."""
    inventory, name = store.Inventory(), f"speasy_{uuid.uuid4().hex[:8]}"
    model = ProductsModel.instance()
    model.mount_inventory([name], inventory,
                          {"cda": {"description": "NASA CDAWeb", "icon": "nasa_test"}})
    yield inventory, [name]
    model.remove_node([name])
    _flush()


def _names(path):
    return [n.name() for n in ProductsModel.node(path).children_nodes()]


def _index(path):
    model, index = ProductsModel.instance(), QModelIndex()
    for name in path:
        index = next(i for i in (model.index(r, 0, index) for r in range(model.rowCount(index)))
                     if i.data(Qt.UserRole) == name)
    return index


def test_the_tree_follows_the_inventory(mounted):
    inventory, path = mounted
    assert _names(path) == []
    inventory.attach("cda", _archive().finish())
    _flush()
    assert _names(path) == ["cda"]
    assert _names([*path, "cda", "ACE", "AC_H0"]) == ["bx", "by"]
    node = ProductsModel.node([*path, "cda", "ACE", "AC_H0", "bx"])
    assert node.path() == ["root", *path, "cda", "ACE", "AC_H0", "bx"]
    assert node.node_type() == ProductsModelNodeType.PARAMETER and node.provider() == "cda"
    assert ProductsModel.node([*path, "cda", "nope"]) is None


def test_labels_are_the_name_metadata_unless_amda(mounted):
    inventory, path = mounted
    a = Archive("amda")
    folder = a.store.add(a.root, "Parameters", "x", FOLDER, "amda", "Parameters", {"name": "AMDA"})
    a.store.add(folder, "imf_mag", "x", PRODUCT, "amda", "imf_mag", {"name": "|b| gse"})
    inventory.attach("amda", a.finish())
    _flush()
    assert _names([*path, "amda"]) == ["Parameters"]
    assert _names([*path, "amda", "Parameters"]) == ["|b| gse"]


def test_what_is_no_product_stays_out(mounted):
    inventory, path = mounted
    a = _archive("amda")
    catalogs = a.add(a.root, "Catalogs")
    a.add(catalogs, "storms", "CatalogIndex")
    a.add(catalogs, "shocks", "TimetableIndex")
    a.add(a.root, "Empty")
    vector = a.add(a.root, "b", PRODUCT)
    a.add(vector, "b0", "ComponentIndex", name="bx")
    template = a.add(a.root, "t", "TemplatedParameterIndex")
    a.add(template, "args", "ArgumentListIndex")
    inventory.attach("amda", a.finish())
    frames = Archive("cdpp3dview")
    transforms = frames.add(frames.root, "Transforms")
    frames.add(transforms, "GSE", PRODUCT, uid="Transforms/GSE")
    frames.add(frames.root, "MMS1", PRODUCT)
    inventory.attach("cdpp3dview", frames.finish())
    _flush()
    assert _names([*path, "amda"]) == ["ACE", "b", "t"]
    assert _names([*path, "amda", "b"]) == [] and _names([*path, "amda", "t"]) == []
    assert _names([*path, "cdpp3dview"]) == ["MMS1"]
    model = ProductsModel.instance()
    assert not model.hasChildren(_index([*path, "amda", "b"]))
    assert model.hasChildren(_index([*path, "amda", "ACE"]))


def test_metadata_of_a_product(mounted):
    inventory, path = mounted
    a = _archive(products=())
    parent = 2  # the dataset
    values = {"units": "nT", "size": 3, "fill": -1e31, "ok": True, "dims": [1, 2], "axes": ["x", "y"], "one": ["x"],
              "nan": [math.nan], "none": None, "nested": {"a": 1}, "mixed": [[1]], "holes": [None], "_private": 1,
              "quote": ['a"b,c]', "é"], "big": 2 ** 40, "void": []}
    a.store.add(parent, "b", "b", PRODUCT, "cda", "AC_H0/b", values)
    inventory.attach("cda", a.finish())
    _flush()
    node = ProductsModel.node([*path, "cda", "ACE", "AC_H0", "b"])
    meta = dict(node.metadata())
    assert math.isnan(meta.pop("nan")[0])
    assert meta == {
        "units": "nT", "size": 3, "fill": -1e31, "ok": True, "dims": [1, 2], "axes": ["x", "y"], "one": ["x"],
        "quote": ['a"b,c]', "é"], "big": 2 ** 40, "void": [],
        "uid": "AC_H0/b", "provider": "cda", "speasy_id": "cda/AC_H0/b", "stable_id": "cda/AC_H0/b",
        "components": ["b"], "instrument_description": "Advanced Composition Explorer 16 s field"}
    assert node.metadata("units") == "nT"
    assert "<b>units:</b> nT" in node.tooltip() and "units: nT" in node.raw_text()


def test_metadata_of_folders_and_archives(mounted):
    inventory, path = mounted
    pixmap = QPixmap(16, 16)
    pixmap.fill(Qt.red)
    Icons.add_icon("nasa_test", QIcon(pixmap))
    inventory.attach("cda", _archive().finish())
    _flush()
    assert ProductsModel.node([*path, "cda"]).metadata() == {"description": "NASA CDAWeb"}
    assert ProductsModel.node([*path, "cda", "ACE"]).metadata() == {"description": "Advanced Composition Explorer"}
    assert not _index([*path, "cda"]).data(Qt.DecorationRole).isNull()


@pytest.mark.parametrize("provider, meta, components, kind", [
    ("cda", {}, ["p"], ParameterType.Scalar),
    ("cda", {"LABL_PTR_1": "['Bx', \"By\", 'Bz']"}, ["Bx", "By", "Bz"], ParameterType.Vector),
    ("cda", {"LABL_PTR_1": "Bx,By"}, ["Bx", "By"], ParameterType.Multicomponents),
    ("cda", {"LABL_PTR_1": ["Bx", "By", "Bz"]}, ["Bx", "By", "Bz"], ParameterType.Vector),
    ("cda", {"LABLAXIS": "|B|"}, ["|B|"], ParameterType.Scalar),
    ("cda", {"LABLAXIS": "[a,b]"}, ["[a", "b]"], ParameterType.Multicomponents),
    ("cda", {"DISPLAY_TYPE": "Spectrogram>y=e"}, ["p"], ParameterType.Spectrogram),
    ("amda", {"display_type": "timeseries"}, ["p"], ParameterType.Scalar),
    ("ssc", {}, ["x", "y", "z"], ParameterType.Vector),
])
def test_components_and_type(mounted, provider, meta, components, kind):
    inventory, path = mounted
    a = Archive(provider)
    a.store.add(a.root, "p", "p", PRODUCT, provider, "p", meta)
    inventory.attach(provider, a.finish())
    _flush()
    node = ProductsModel.node([*path, provider, "p"])
    assert (list(node.metadata("components")), node.parameter_type()) == (components, kind)


def test_descriptions_are_joined_without_stray_spaces(mounted):
    inventory, path = mounted
    a = Archive("cda")
    folder = a.add(a.add(a.root, "m", desc=" Genesis "), "i", desc="Ion Monitor ")
    a.add(folder, "p", PRODUCT)
    inventory.attach("cda", a.finish())
    _flush()
    assert ProductsModel.node([*path, "cda", "m", "i", "p"]).metadata("instrument_description") == "Genesis Ion Monitor"


def test_components_of_an_amda_vector(mounted):
    inventory, path = mounted
    a = Archive("amda")
    b = a.add(a.root, "b", PRODUCT)
    for i, n in enumerate(("bx", "by", "bz")):
        a.add(b, f"b{i}", "ComponentIndex", name=n)
    inventory.attach("amda", a.finish())
    _flush()
    node = ProductsModel.node([*path, "amda", "b"])
    assert node.metadata("components") == ["bx", "by", "bz"] and node.parameter_type() == ParameterType.Vector


def test_changes_keep_the_rest_of_the_tree(mounted):
    """Each change is announced: a model tester watches, and indexes elsewhere stay valid."""
    inventory, path = mounted
    model = ProductsModel.instance()
    tester = QAbstractItemModelTester(model, QAbstractItemModelTester.FailureReportingMode.Fatal)
    inventory.attach("cda", _archive().finish())
    inventory.attach("amda", _archive("amda").finish())
    _flush()
    kept = QPersistentModelIndex(_index([*path, "amda", "ACE", "AC_H0", "by"]))
    gone = QPersistentModelIndex(_index([*path, "cda", "ACE", "AC_H0", "by"]))
    inventory.attach("cda", _archive(products=("bz",)).finish())
    _flush()
    assert _names(path) == ["cda", "amda"]
    assert _names([*path, "cda", "ACE", "AC_H0"]) == ["bz"]
    assert kept.isValid() and kept.data() == "by" and not gone.isValid()
    inventory.detach("cda")
    _flush()
    assert _names(path) == ["amda"] and kept.isValid()
    del tester


@pytest.mark.parametrize("kind", ["ParameterIndex", "TemplatedParameterIndex", "VirtualProduct"])
def test_every_kind_of_product_shows(mounted, kind):
    """The kinds the store searches in: speasy_inventory_store's LEAF_KINDS."""
    inventory, path = mounted
    a = Archive("virtual")
    a.add(a.add(a.root, "plasma"), "beta", kind, uid="plasma/beta")
    inventory.attach("virtual", a.finish())
    node = ProductsModel.node([*path, "virtual", "plasma", "beta"])
    assert node.node_type() == ProductsModelNodeType.PARAMETER
    assert node.metadata("speasy_id") == "virtual/plasma/beta"


def test_what_was_just_published_is_found(mounted):
    """As after add_node: a script publishes a product, then plots it, without a turn of the event loop."""
    inventory, path = mounted
    seen = []

    def publish_more():
        if not seen:
            inventory.attach("amda", _archive("amda").finish())
            seen.append(ProductsModel.node([*path, "cda"]) is not None)
    model = ProductsModel.instance()
    model.inventory_changed.connect(publish_more)
    inventory.attach("cda", _archive().finish())
    assert ProductsModel.node([*path, "cda", "ACE", "AC_H0", "bx"]) is not None
    assert seen == [True]
    assert _names(path) == ["cda", "amda"]
    model.inventory_changed.disconnect(publish_more)


def test_a_refresh_keeps_the_nodes_still_there(mounted):
    """Plots hold their product's node, and views their open folders: a refreshed archive must not replace them."""
    inventory, path = mounted
    model = ProductsModel.instance()
    tester = QAbstractItemModelTester(model, QAbstractItemModelTester.FailureReportingMode.Fatal)
    inventory.attach("cda", _archive(products=("bx", "by", "bz")).finish())
    _flush()
    dataset = [*path, "cda", "ACE", "AC_H0"]
    node = ProductsModel.node([*dataset, "by"])
    assert node.metadata("UNITS") == "nT"
    folder = QPersistentModelIndex(_index(dataset))
    refreshed = _archive(products=("b0",))
    refreshed.add(2, "by", PRODUCT, uid="AC_H0/by", UNITS="T")
    refreshed.add(2, "bz", FOLDER)
    inventory.attach("cda", refreshed.finish())
    _flush()
    assert folder.isValid() and _names(dataset) == ["b0", "by"]
    assert node.path() == ["root", *dataset, "by"]
    assert node.metadata("UNITS") == "T" and node.metadata("speasy_id") == "cda/AC_H0/by"
    assert model.loaded_node_count(path) == 5
    del tester


def test_a_product_turned_folder_is_another_node(mounted):
    inventory, path = mounted
    a = Archive("cda")
    a.add(a.root, "b", PRODUCT)
    inventory.attach("cda", a.finish())
    _flush()
    assert ProductsModel.node([*path, "cda", "b"]).node_type() == ProductsModelNodeType.PARAMETER
    a = Archive("cda")
    a.add(a.add(a.root, "b"), "bx", PRODUCT)
    inventory.attach("cda", a.finish())
    _flush()
    assert ProductsModel.node([*path, "cda", "b"]).node_type() == ProductsModelNodeType.FOLDER
    assert _names([*path, "cda", "b"]) == ["bx"]


def test_a_folder_appears_with_its_first_product(mounted):
    inventory, path = mounted
    model = ProductsModel.instance()
    a = _archive()
    lazy = a.add(a.root, "server")
    segment = inventory.attach("cda", a.finish())
    _flush()
    assert _names([*path, "cda"]) == ["ACE"]
    rows = []
    model.rowsInserted.connect(lambda parent, first, last: rows.append((parent.data(), first, last)))
    content = Archive("cda")
    content.add(content.root, "field", PRODUCT)
    inventory.fill((segment << 32) | lazy, content.finish())
    _flush()
    assert _names([*path, "cda"]) == ["ACE", "server"]
    assert _names([*path, "cda", "server"]) == ["field"]
    assert rows == [("cda", 1, 1)]


def test_nodes_added_by_plugins_live_next_to_the_inventory(mounted):
    inventory, path = mounted
    model = ProductsModel.instance()
    inventory.attach("cda", _archive().finish())
    _flush()
    for where in (path, [*path, "cda", "ACE"]):
        assert model.add_node(where, ProductsModelNode("mine", "p", {}, ProductsModelNodeType.PARAMETER,
                                                       ParameterType.Scalar))
    inventory.attach("amda", _archive("amda").finish())
    _flush()
    assert sorted(_names(path)) == ["amda", "cda", "mine"]
    assert _names([*path, "cda", "ACE"]) == ["AC_H0", "mine"]


def test_nodes_are_created_on_demand(mounted):
    inventory, path = mounted
    a = Archive("cda")
    for d in range(200):
        dataset = a.add(a.root, f"d{d}", DATASET)
        for p in range(50):
            a.add(dataset, f"p{p}", PRODUCT, uid=f"d{d}/p{p}")
    inventory.attach("cda", a.finish())
    _flush()
    model = ProductsModel.instance()
    assert model.rowCount(_index([*path, "cda"])) == 200
    assert model.loaded_node_count(path) == 201


def test_another_thread_never_creates_nodes(mounted):
    inventory, path = mounted
    inventory.attach("cda", _archive().finish())
    _flush()
    found = []
    deep = [*path, "cda", "ACE", "AC_H0", "bx"]
    worker = threading.Thread(target=lambda: found.append(ProductsModel.node(deep)))
    worker.start()
    worker.join(5)
    assert found == [None]
    assert ProductsModel.node(deep) is not None


def test_changes_from_another_thread(mounted):
    inventory, path = mounted

    def work():
        for i in range(50):
            inventory.attach(f"a{i % 5}", _archive(f"a{i % 5}", (f"p{i}",)).finish())
    worker = threading.Thread(target=work)
    worker.start()
    while worker.is_alive():
        QCoreApplication.processEvents()
    _flush()
    assert _names(path) == [f"a{i}" for i in range(5)]
    assert _names([*path, "a4", "ACE", "AC_H0"]) == ["p49"]


def test_removing_the_mount_point_closes_the_connection(mounted):
    inventory, path = mounted
    inventory.attach("cda", _archive().finish())
    _flush()
    ProductsModel.node([*path, "cda", "ACE", "AC_H0", "bx"]).metadata()
    ProductsModel.instance().remove_node(path)
    _flush()
    inventory.detach("cda")
    del inventory
    gc.collect()
    _flush()
    assert ProductsModel.node(path) is None


@pytest.mark.parametrize("wrong", [None, object(), 3])
def test_only_an_inventory_can_be_mounted(qtbot, wrong):
    with pytest.raises(TypeError):
        ProductsModel.instance().mount_inventory(["x"], wrong, {})
    assert ProductsModel.node(["x"]) is None


def _own(kind=PRODUCT, provider="mine", **meta):
    """A product published by itself: no archive, no uid."""
    s = store.NativeStore()
    s.add(None, "", "", kind, provider, "", meta)
    s.finish()
    return s


def test_a_product_without_uid_says_everything_itself(mounted):
    """Virtual products, scenes...: what is computed for an archive's product would be wrong for them."""
    inventory, path = mounted
    declared = {"stable_id": "a//b", "components": ["x", "y", "z"], "description": "d"}
    inventory.add(["a", "b"], _own("VirtualProduct", _parameter_type="Multicomponents", _display_name="B!", **declared))
    inventory.add(["a", "c"], _own())
    node, bare = ProductsModel.node([*path, "a", "b"]), ProductsModel.node([*path, "a", "c"])
    assert node.metadata() == declared and bare.metadata() == {}
    assert node.parameter_type() == ParameterType.Multicomponents and bare.parameter_type() == ParameterType.Scalar
    assert (node.name(), node.display_name(), bare.display_name()) == ("b", "B!", "c")
    assert node.provider() == "mine"


def test_publishing_again_updates_the_node(mounted):
    inventory, path = mounted
    inventory.add(["vp"], _own(provider="first", _display_name="one"))
    node = ProductsModel.node([*path, "vp"])
    inventory.add(["vp"], _own(provider="second", _display_name="two", units="nT"))
    assert ProductsModel.node([*path, "vp"]) is node
    assert (node.provider(), node.display_name(), node.metadata()) == ("second", "two", {"units": "nT"})


def test_an_archive_reads_the_same_wherever_it_sits(qtbot, mounted):
    """An inventory inside another one: the rules follow the archive, not the depth."""
    outer, path = mounted
    inner = store.Inventory()
    outer.attach("speasy", inner)
    a = Archive("amda")
    a.store.set_meta(a.root, "name", "not a label")
    a.store.set_meta(a.root, "desc", "not an instrument")
    m = a.add(a.root, "m", desc="Mission")
    a.add(m, "p", PRODUCT)
    inner.attach("amda", a.finish())
    node = ProductsModel.node([*path, "speasy", "amda", "m", "p"])
    assert node.path() == ["root", *path, "speasy", "amda", "m", "p"]
    assert node.metadata()["instrument_description"] == "Mission"
    assert node.provider() == "amda" and node.metadata()["speasy_id"] == "amda/p"
    inner.detach("amda")
    _flush()
    assert _names(path) == []


def test_folders_are_described_by_path(qtbot):
    inventory, name = store.Inventory(), f"described_{uuid.uuid4().hex[:8]}"
    inner = store.Inventory()
    inventory.attach("speasy", inner)
    inner.attach("cda", _archive().finish())
    ProductsModel.instance().mount_inventory([name], inventory, {"speasy": {"description": "all"},
                                                                 "speasy//cda": {"description": "NASA CDAWeb"}})
    try:
        for path, expected in ((["speasy"], "all"), (["speasy", "cda"], "NASA CDAWeb"),
                               (["speasy", "cda", "ACE"], "Advanced Composition Explorer")):
            assert ProductsModel.node([name, *path]).metadata("description") == expected
    finally:
        ProductsModel.instance().remove_node([name])


def _plugin_product(name="theirs"):
    return ProductsModelNode(name, "plugin", {}, ProductsModelNodeType.PARAMETER, ParameterType.Scalar)


@pytest.mark.parametrize("plugin_first", [True, False])
def test_a_folder_known_to_both_is_one_node(mounted, plugin_first):
    inventory, path = mounted
    model = ProductsModel.instance()
    tester = QAbstractItemModelTester(model, QAbstractItemModelTester.FailureReportingMode.Fatal)
    steps = [lambda: model.add_node([*path, "My", "deep"], _plugin_product()),
             lambda: inventory.add(["My", "deep", "ours"], _own())]
    for step in steps if plugin_first else reversed(steps):
        step()
        _flush()
    assert _names(path) == ["My"]
    assert sorted(_names([*path, "My", "deep"])) == ["ours", "theirs"]
    inventory.remove(["My", "deep", "ours"])
    _flush()
    assert _names([*path, "My", "deep"]) == ["theirs"]
    inventory.add(["My", "deep", "again"], _own())
    assert sorted(_names([*path, "My", "deep"])) == ["again", "theirs"]
    model.remove_node([*path, "My", "deep", "theirs"])
    inventory.remove(["My", "deep", "again"])
    _flush()
    del tester


def test_a_plugin_replacing_an_inventory_folder_keeps_its_products(mounted):
    inventory, path = mounted
    inventory.add(["My", "ours"], _own())
    _flush()
    folder = ProductsModelNode("My")
    folder.add_child(_plugin_product())
    ProductsModel.instance().add_node(path, folder)
    _flush()
    assert _names(path) == ["My"] and sorted(_names([*path, "My"])) == ["ours", "theirs"]


def test_removing_an_inventory_s_node_asks_its_owner(mounted):
    """Its row would come back with the next change if the model alone dropped it."""
    inventory, path = mounted
    model, asked = ProductsModel.instance(), []
    inventory.add(["My", "ours"], _own())
    model.add_node([*path, "My"], _plugin_product())
    model.removal_requested.connect(asked.append)
    try:
        model.remove_node(["root", *path, "My", "ours"])
        assert asked == [[*path, "My", "ours"]] and "ours" in _names([*path, "My"])
        model.removal_requested.connect(lambda requested: inventory.remove(["My", "ours"]))
        model.remove_node([*path, "My", "ours"])
        assert _names([*path, "My"]) == ["theirs"]
        inventory.add(["My", "ours"], _own())
        assert len(_names([*path, "My"])) == 2
        model.remove_node([*path, "My"])
        assert ProductsModel.node([*path, "My"]) is None
    finally:
        model.removal_requested.disconnect()


@pytest.mark.parametrize("theirs_is_folder", [True, False])
@pytest.mark.parametrize("archive_first", [True, False])
def test_siblings_with_one_name_next_to_a_plugin_s_node(qtbot, theirs_is_folder, archive_first):
    """An archive goes by its key, its neighbour by its name: the store shows the second one by its key."""
    archive = Archive("same")
    archive.store.set_meta(archive.root, "name", "a label")
    archive.add(archive.root, "p", PRODUCT)
    neighbour = store.NativeStore()
    neighbour.add(None, "", "same", PRODUCT, "mine", "", {})
    neighbour.finish()
    inventory, path = store.Inventory(), [f"twins_{uuid.uuid4().hex[:8]}"]
    steps = [lambda: inventory.attach("same", archive.finish()), lambda: inventory.add(["k"], neighbour)]
    for step in steps if archive_first else reversed(steps):
        step()
    theirs = ProductsModelNode("same") if theirs_is_folder else _plugin_product("same")
    ProductsModel.instance().add_node(path, theirs)
    ProductsModel.instance().mount_inventory(path, inventory, {})
    _flush()
    try:
        assert sorted(_names(path)) == ["k", "same"]
    finally:
        ProductsModel.instance().remove_node(path)


def test_a_slot_changing_the_inventory_while_a_folder_is_replaced(mounted):
    """node() applies the pending changes: not in the middle of a reconciliation."""
    inventory, path = mounted
    model, busy = ProductsModel.instance(), []
    for i in range(20):
        inventory.add(["My", f"p{i}"], _own())
    _flush()

    def change(*_):
        if len(busy) < 30:
            busy.append(1)
            inventory.remove(["My", f"p{len(busy) % 20}"])
            inventory.add(["My", f"n{len(busy)}"], _own())
            ProductsModel.node([*path, "My", "p3"])

    model.rowsInserted.connect(change)
    try:
        model.add_node(path, ProductsModelNode("My"))
    finally:
        model.rowsInserted.disconnect(change)
    _flush()
    names = _names([*path, "My"])
    assert len(names) == len(set(names)) and "n1" in names and "p1" not in names


def test_nodes_are_read_while_others_take_and_leave_their_folder():
    """No crash nor deadlock. In its own process: a crash must not take the suite along."""
    code = """
import threading, time
from PySide6.QtWidgets import QApplication
app = QApplication([])
from SciQLopPlots import ParameterType, ProductsModel, ProductsModelNode, ProductsModelNodeType
from speasy_inventory_store import Inventory, NativeStore

def product(name, provider):
    s = NativeStore(); s.add(None, "", name, "VirtualProduct", provider, "", {"_display_name": provider}); s.finish()
    return s

model, inventory = ProductsModel.instance(), Inventory()
model.mount_inventory(["m"], inventory, {})
model.add_node(["m", "My"], ProductsModelNode("theirs", "plugin", {}, ProductsModelNodeType.PARAMETER,
                                               ParameterType.Scalar))
inventory.add(["vp"], product("vp", "p" * 40))
folder, vp, stop, seen = ProductsModel.node(["m", "My"]), ProductsModel.node(["m", "vp"]), threading.Event(), set()

def read():
    while not stop.is_set():
        folder.metadata(); folder.tooltip()
        seen.add(vp.provider()); seen.add(vp.display_name())

def change():
    i = 0
    while not stop.is_set():
        i += 1
        inventory.add(["My", "ours"], product("ours", "x"))
        inventory.add(["vp"], product("vp", "pq"[i % 2] * 40))
        time.sleep(0.0002)
        inventory.remove(["My", "ours"])

# The event loop applies the changes, without the GIL.
threads = [threading.Thread(target=t) for t in (read, read, change)]
[t.start() for t in threads]
end = time.monotonic() + 1
while time.monotonic() < end:
    app.processEvents()
stop.set(); [t.join() for t in threads]
assert seen <= {"p" * 40, "q" * 40}, seen
print("fine")
"""
    done = subprocess.run([sys.executable, "-X", "faulthandler", "-c", code], capture_output=True, text=True, timeout=60,
                          cwd=tempfile.gettempdir())
    assert done.returncode == 0 and "fine" in done.stdout, done.stderr[-2000:]


@pytest.mark.parametrize("signal, removed", [("rowsRemoved", [["m", "My", "p1"], ["m", "My", "p2"]]),
                                             ("rowsInserted", [["m", "My", "p1"], ["m", "My", "p2"]]),
                                             ("rowsRemoved", [["m"]]), ("rowsInserted", [["m"]])])
def test_a_slot_removes_nodes_while_the_tree_follows_the_inventory(signal, removed):
    """In its own process: a crash must not take the suite along."""
    code = f"""
from PySide6.QtWidgets import QApplication
app = QApplication([])
from SciQLopPlots import ParameterType, ProductsModel, ProductsModelNode, ProductsModelNodeType
from speasy_inventory_store import Inventory, NativeStore

def product(name):
    s = NativeStore(); s.add(None, "", name, "VirtualProduct", "mine", "", {{}}); s.finish()
    return s

model, inventory, removed = ProductsModel.instance(), Inventory(), {removed!r}
model.mount_inventory(["m"], inventory, {{}})
for name in ("p1", "p2"):
    model.add_node(["m", "My"], ProductsModelNode(name, "plugin", {{}}, ProductsModelNodeType.PARAMETER,
                                                  ParameterType.Scalar))
for name in "abcd":
    inventory.add(["My", name], product(name))
app.processEvents()
assert [n.name() for n in ProductsModel.node(["m", "My"]).children_nodes()] == ["p1", "p2", *"abcd"]

def remove(*_):
    while removed:
        model.remove_node(removed.pop())

model.{signal}.connect(remove)
for name in "abc":
    inventory.remove(["My", name])
for name in "efg":
    inventory.add(["My", name], product(name))
for _ in range(10):
    app.processEvents()
assert not removed
folder = ProductsModel.node(["m", "My"])
print("fine", folder and [n.name() for n in folder.children_nodes()])
"""
    done = subprocess.run([sys.executable, "-X", "faulthandler", "-c", code], capture_output=True, text=True, timeout=60,
                          cwd=tempfile.gettempdir())
    left = None if removed == [["m"]] else ["d", "e", "f", "g"]
    assert done.returncode == 0 and done.stdout.strip() == f"fine {left}", done.stderr[-2000:]


def test_a_product_published_by_the_inventory_replaces_a_plugin_s(mounted):
    inventory, path = mounted
    ProductsModel.instance().add_node(path, _plugin_product("x"))
    inventory.add(["x"], _own(provider="ours"))
    assert ProductsModel.node([*path, "x"]).provider() == "ours" and _names(path) == ["x"]


def test_mounted_at_the_root():
    """In its own process: nothing unmounts the root."""
    code = """
from PySide6.QtTest import QAbstractItemModelTester
from PySide6.QtWidgets import QApplication
app = QApplication([])
from SciQLopPlots import (ParameterType, ProductsFlatFilterModel, ProductsModel, ProductsModelNode,
                          ProductsModelNodeType, ProductsTreeFilterModel, QueryParser)
from speasy_inventory_store import Inventory, NativeStore

def product(name):
    s = NativeStore(); s.add(None, "", name, "VirtualProduct", "mine", "", {"description": name}); s.finish()
    return s

model, inventory = ProductsModel.instance(), Inventory()
tester = QAbstractItemModelTester(model, QAbstractItemModelTester.FailureReportingMode.Fatal)
model.mount_inventory([], inventory, {})
flat, tree = ProductsFlatFilterModel(model), ProductsTreeFilterModel()
tree.setSourceModel(model)
inventory.add(["Scenes", "field"], product("field"))
assert model.rowCount() == 0
early = ProductsFlatFilterModel(model)
early.set_query(QueryParser.parse("field"))
assert early.searching(), "a search before the first row must wait for the inventory"
model.add_node(["Scenes"], ProductsModelNode("field two", "plugin", {}, ProductsModelNodeType.PARAMETER,
                                             ParameterType.Scalar))
for m in (flat, tree):
    m.set_query(QueryParser.parse("field"))
import time
end = time.monotonic() + 10
while time.monotonic() < end and (flat.rowCount() < 2 or tree.rowCount() < 1):
    app.processEvents(); time.sleep(0.01)
assert flat.rowCount() == 2, flat.rowCount()
assert tree.rowCount() == 1 and tree.rowCount(tree.index(0, 0)) == 2
assert ProductsModel.node(["Scenes", "field"]).path() == ["root", "Scenes", "field"]
for i in range(6000):
    inventory.add([f"p{i % 3}"], product("p"))
app.processEvents()
assert sorted(n.name() for n in ProductsModel.node(["root"]).children_nodes()) == ["Scenes", "p0", "p1", "p2"]
print("fine")
"""
    done = subprocess.run([sys.executable, "-c", code], capture_output=True, text=True, timeout=60,
                          cwd=tempfile.gettempdir())
    assert done.returncode == 0 and "fine" in done.stdout, done.stderr

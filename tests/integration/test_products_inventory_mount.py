"""``ProductsModel.mount_inventory``: the products tree reads Speasy's inventory store in place.

Nodes are created when a view or ``ProductsModel.node`` asks for them. What they show follows the rules SciQLop
applied when it copied Speasy's tree: labels are product paths, saved in templates, so they must not move.
"""
import gc
import math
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
    model.mount_inventory([name], inventory, "Speasy",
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
    assert node.node_type() == ProductsModelNodeType.PARAMETER and node.provider() == "Speasy"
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
    lazy = a.add(a.root, "server", "HapiServerIndex")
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
        ProductsModel.instance().mount_inventory(["x"], wrong, "Speasy", {})
    assert ProductsModel.node(["x"]) is None

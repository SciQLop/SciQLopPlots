"""Searching a mounted inventory: same answers as with one node per product, and no node created."""
import threading
import time
import uuid

import pytest
from PySide6.QtCore import QCoreApplication, QModelIndex, Qt
from PySide6.QtTest import QAbstractItemModelTester
from PySide6.QtWidgets import QTreeView

from SciQLopPlots import (ParameterType, ProductsFlatFilterModel, ProductsModel, ProductsModelNode,
                          ProductsModelNodeType, ProductsTreeFilterModel, ProductsView, QueryParser, ScoreMergeStrategy)

store = pytest.importorskip("speasy_inventory_store")

ProductsCoverageRole = Qt.UserRole + 11
FOLDER, PRODUCT = "SpeasyIndex", "ParameterIndex"
MISSIONS = {
    "ACE": {"fgm": {"b_gse": dict(units="nT", LABL_PTR_1="Bx,By,Bz", start_date="1997-09-02", stop_date="2020-01-01"),
                    "b_mag": dict(units="nT", start_date="1997-09-02", stop_date="2020-01-01")},
            "swe": {"density": dict(units="cm-3", start_date="1998-02-04", stop_date="2024-06-01")}},
    "MMS1": {"fgm": {"b_gsm": dict(units="nT", LABL_PTR_1="Bx,By,Bz", start_date="2015-09-01")},
             "fpi": {"ions": dict(units="keV", DISPLAY_TYPE="spectrogram", CATDESC="Ion: energy flux")}},
}


def _inventory_store(missions=MISSIONS, provider="cda"):
    s = store.NativeStore()
    root = s.add(None, "", provider, FOLDER, provider, provider, None)
    for mission, instruments in missions.items():
        m = s.add(root, mission, mission, FOLDER, provider, mission, {"desc": f"{mission} mission"})
        for instrument, products in instruments.items():
            i = s.add(m, instrument, instrument, FOLDER, provider, f"{mission}/{instrument}", {})
            for name, meta in products.items():
                s.add(i, name, name, PRODUCT, provider, f"{mission}/{instrument}/{name}", meta)
    s.finish()
    return s


def _copied_nodes(mounted):
    """The same tree, one node per product, made from what the mounted nodes show."""
    if mounted.node_type() == ProductsModelNodeType.PARAMETER:
        return ProductsModelNode(mounted.name(), mounted.provider(), mounted.metadata(),
                                 ProductsModelNodeType.PARAMETER, mounted.parameter_type())
    copy = ProductsModelNode(mounted.name(), mounted.metadata())
    for child in mounted.children_nodes():
        copy.add_child(_copied_nodes(child))
    return copy


def _mount(missions=MISSIONS):
    path = [f"speasy_{uuid.uuid4().hex[:8]}"]
    inventory = store.Inventory()
    ProductsModel.instance().mount_inventory(path, inventory, {})
    inventory.attach("cda", _inventory_store(missions))
    _flush()
    return inventory, path


def _flush(n=10):
    for _ in range(n):
        QCoreApplication.processEvents()


@pytest.fixture
def clean_model(qtbot):
    model = ProductsModel.instance()
    kept = {model.index(r, 0).data(Qt.UserRole) for r in range(model.rowCount())}
    yield model
    for name in [model.index(r, 0).data(Qt.UserRole) for r in range(model.rowCount())]:
        if name not in kept:
            model.remove_node([name])
    _flush()


@pytest.fixture
def mounted(clean_model):
    return _mount()


def _nodes(path):
    return ProductsModel.instance().loaded_node_count(path)


def _dragged(flat):
    return [p for p in flat.mimeData([flat.index(r, 0) for r in range(flat.rowCount())]).text().split("\n") if p]


def _products(flat, path):
    """{path below the archive: relevance} of the results under `path`."""
    paths = [p.split("//") for p in _dragged(flat)]
    return {"/".join(p[3:]) for p in paths if p[1] == path[0]}


def _search(qtbot, filter_model, query):
    filter_model.set_query(QueryParser.parse(query))
    qtbot.waitUntil(lambda: not filter_model.searching(), timeout=5000)
    _flush(2)


def _tree_filter():
    proxy = ProductsTreeFilterModel()
    proxy.setSourceModel(ProductsModel.instance())
    return proxy


def _shown(proxy, index=QModelIndex()):
    """Paths of the products a tree filter shows."""
    found = set()
    for row in range(proxy.rowCount(index)):
        child = proxy.index(row, 0, index)
        name = child.data(Qt.UserRole)
        if proxy.hasChildren(child):
            below = _shown(proxy, child)
            assert below, f"{name} opens on nothing"
            found |= {f"{name}/{b}" for b in below}
        else:
            found.add(name)
    return found


QUERIES = ["", "ace", "b_gse", "mms1 fgm", "density", "zzzzz", "units:nT", "units:nt ace", "provider:speasy",
           "provider:cda", "type:vector", "type:Spectrogram", "type:scalar units:nT", "after:2021", "before:2000 ace",
           "after:2016 before:1999", "speasy_id:cda/ACE/fgm/b_gse", "uid:nope", '"energy flux"', '"Ion: energy"',
           "components:density", 'instrument_description:"ACE mission"', "ACE mission b"]


@pytest.mark.parametrize("query", QUERIES)
def test_same_results_as_with_nodes(qtbot, mounted, query):
    _, path = mounted
    copy = f"copy_{uuid.uuid4().hex[:8]}"
    archive = _copied_nodes(ProductsModel.node([*path, "cda"]))
    ProductsModel.instance().add_node([copy], archive)
    flat = ProductsFlatFilterModel(ProductsModel.instance())
    _search(qtbot, flat, query)
    assert _products(flat, path) == _products(flat, [copy])


@pytest.mark.parametrize("query, expected", [
    ("units:nT", {"ACE/fgm/b_gse", "ACE/fgm/b_mag", "MMS1/fgm/b_gsm"}),
    ("type:vector", {"ACE/fgm/b_gse", "MMS1/fgm/b_gsm"}),
    ("provider:cda units:keV", {"MMS1/fpi/ions"}),
    ("provider:other", set()),
    ("after:2021", {"ACE/swe/density"}),
])
def test_filters(qtbot, mounted, query, expected):
    flat = ProductsFlatFilterModel(ProductsModel.instance())
    _search(qtbot, flat, query)
    assert _products(flat, mounted[1]) == expected


def test_the_list_creates_no_node(qtbot, mounted):
    _, path = mounted
    before = _nodes(path)
    flat = ProductsFlatFilterModel(ProductsModel.instance())
    _search(qtbot, flat, "provider:cda b_gse")
    index = flat.index(0, 0)
    assert index.data() == index.data(Qt.UserRole) == "b_gse"
    assert "<b>units:</b> nT" in index.data(Qt.ToolTipRole)
    assert flat.mimeData([index]).text() == "//".join(["root", *path, "cda", "ACE", "fgm", "b_gse"])
    assert _nodes(path) == before == 1


def test_the_tree_shows_matches_and_the_folders_above(qtbot, mounted):
    _, path = mounted
    proxy = _tree_filter()
    _search(qtbot, proxy, "units:nT provider:cda")
    assert _nodes(path) == 1
    shown = {p for p in _shown(proxy) if p.startswith(path[0])}
    prefix = f"{path[0]}/cda"
    assert shown == {f"{prefix}/ACE/fgm/b_gse", f"{prefix}/ACE/fgm/b_mag", f"{prefix}/MMS1/fgm/b_gsm"}
    _search(qtbot, proxy, "")
    assert f"{prefix}/ACE/swe/density" in _shown(proxy)


def test_the_filtered_tree_is_a_consistent_model(qtbot, mounted):
    inventory, path = mounted
    proxy = ProductsTreeFilterModel()
    proxy.setSourceModel(ProductsModel.instance())
    tester = QAbstractItemModelTester(proxy, QAbstractItemModelTester.FailureReportingMode.Fatal)
    for query in ("units:nT", "zzzzz", "density", ""):
        _search(qtbot, proxy, query)
        inventory.attach("cda", _inventory_store())
        _flush()
    tester.deleteLater()
    _flush()


def test_a_view_on_the_filtered_tree_opens_only_what_it_shows(qtbot, clean_model):
    _, path = _mount({f"M{i}": {"x": {f"p{j}": {} for j in range(50)}} for i in range(40)})
    proxy = _tree_filter()
    view = QTreeView()
    qtbot.addWidget(view)
    view.setModel(proxy)
    view.show()
    host = next(proxy.index(r, 0) for r in range(proxy.rowCount())
                if proxy.index(r, 0).data(Qt.UserRole) == path[0])
    view.expand(host)
    view.expand(proxy.index(0, 0, host))
    _flush()
    assert _nodes(path) == 41  # the archive and its missions
    _search(qtbot, proxy, "p7")
    _flush()
    assert _nodes(path) < 100


def test_coverage_counts_products_without_nodes(qtbot, mounted):
    _, path = mounted
    proxy = _tree_filter()
    _search(qtbot, proxy, "density units:cm-3")
    host = next(proxy.index(r, 0) for r in range(proxy.rowCount())
                if proxy.index(r, 0).data(Qt.UserRole) == path[0])
    assert host.data(ProductsCoverageRole).startswith("1/5")
    assert proxy.index(0, 0, host).data(ProductsCoverageRole).startswith("1/5")


@pytest.mark.parametrize("strategy", [ScoreMergeStrategy.Max, ScoreMergeStrategy.Override])
def test_scores_computed_elsewhere(qtbot, mounted, strategy):
    _, path = mounted
    key = " ".join(["root", *path, "cda", "MMS1", "fpi", "ions"])
    for model in (ProductsFlatFilterModel(ProductsModel.instance()), _tree_filter()):
        _search(qtbot, model, "b_gse")
        model.set_signal_enabled("smart", True)
        model.set_score_merge_strategy(strategy)
        model.set_override_signal("smart")
        model.set_external_scores("smart", {key: 1.0})
        _flush(3)
        qtbot.waitUntil(lambda: not model.searching(), timeout=5000)
        found = (_products(model, path) if isinstance(model, ProductsFlatFilterModel)
                 else {p.split("/", 2)[2] for p in _shown(model) if p.startswith(path[0])})
        assert "MMS1/fpi/ions" in found
        assert ("ACE/fgm/b_gse" in found) == (strategy == ScoreMergeStrategy.Max)


def test_scores_pushed_at_any_moment_of_a_search_count(qtbot, mounted):
    """Products of plugins are searched on this thread, in several rounds; the inventory's in the background."""
    _, path = mounted
    model, plugin = ProductsModel.instance(), f"plugin_{uuid.uuid4().hex[:8]}"
    folder = ProductsModelNode(plugin)
    for i in range(12000):
        folder.add_child(ProductsModelNode(f"n{i}", "plugin", {}, ProductsModelNodeType.PARAMETER,
                                           ParameterType.Scalar))
    model.add_node([], folder)
    ours, theirs = " ".join(["root", *path, "cda", "MMS1", "fpi", "ions"]), f"root {plugin} n0"
    try:
        for filter_model in (ProductsFlatFilterModel(model), _tree_filter()):
            filter_model.set_signal_enabled("smart", True)
            for rounds in range(9):
                filter_model.set_external_scores("smart", {})
                _search(qtbot, filter_model, "b_gse")
                filter_model.set_query(QueryParser.parse("b_gse"))
                _flush(rounds)
                filter_model.set_external_scores("smart", {ours: 1.0, theirs: 1.0})
                _flush(1)
                qtbot.waitUntil(lambda: not filter_model.searching(), timeout=5000)
                found = ({"/".join(p.split("//")[1:]) for p in _dragged(filter_model)}
                         if isinstance(filter_model, ProductsFlatFilterModel) else _shown(filter_model))
                assert {f"{path[0]}/cda/MMS1/fpi/ions", f"{plugin}/n0"} <= found, rounds
    finally:
        model.remove_node([plugin])


def test_a_change_where_no_node_exists_updates_the_results(qtbot, mounted):
    inventory, path = mounted
    flat, tree = ProductsFlatFilterModel(ProductsModel.instance()), _tree_filter()
    for model in (flat, tree):
        _search(qtbot, model, "units:volts")
    assert _products(flat, path) == set()
    changed = {"ACE": {"efi": {"e": dict(units="volts")}}}
    thread = threading.Thread(target=lambda: inventory.attach("cda", _inventory_store(changed)))
    thread.start()
    thread.join()
    qtbot.waitUntil(lambda: _products(flat, path) == {"ACE/efi/e"}, timeout=5000)
    qtbot.waitUntil(lambda: any(p.endswith("ACE/efi/e") for p in _shown(tree)), timeout=5000)


def test_unmounting_during_a_search(qtbot, clean_model):
    for _ in range(20):
        _, path = _mount()
        flat, tree = ProductsFlatFilterModel(ProductsModel.instance()), _tree_filter()
        flat.set_query(QueryParser.parse("b_gse"))
        tree.set_query(QueryParser.parse("b_gse"))
        ProductsModel.instance().remove_node(path)
        qtbot.waitUntil(lambda: not flat.searching() and not tree.searching(), timeout=5000)
        assert _products(flat, path) == set()


def test_a_model_deleted_during_its_search(qtbot, mounted):
    for _ in range(20):
        flat = ProductsFlatFilterModel(ProductsModel.instance())
        flat.set_query(QueryParser.parse("b_gse"))
        del flat
        _flush(3)


def test_corpus_snapshot_covers_the_inventory(qtbot, mounted):
    _, path = mounted
    snapshot = ProductsFlatFilterModel(ProductsModel.instance()).corpus_snapshot()
    assert _nodes(path) == 1
    node = ProductsModel.node([*path, "cda", "ACE", "fgm", "b_gse"])
    assert snapshot[" ".join(node.path())] == node.raw_text()


def test_texts_of_an_inventory_from_another_thread(qtbot, mounted):
    """What the snapshot says, without the model: the GUI thread doesn't wait for a big inventory."""
    inventory, path = mounted
    ProductsModel.instance().add_node(path[:1], ProductsModelNode(
        "own", "test", {"units": "nT"}, ProductsModelNodeType.PARAMETER, ParameterType.Scalar))
    flat = ProductsFlatFilterModel(ProductsModel.instance())
    own, everything = flat.corpus_snapshot(False), flat.corpus_snapshot()
    texts = []
    reader = threading.Thread(
        target=lambda: texts.append(ProductsModel.inventory_texts(inventory, " ".join(["root", *path]))))
    reader.start()
    reader.join()
    assert _nodes(path) == 1
    assert any(p.endswith(" own") for p in own) and not set(own) & set(texts[0])
    assert texts[0] and everything == {**own, **texts[0]}


def test_texts_of_what_is_no_inventory():
    with pytest.raises(TypeError, match="Inventory"):
        ProductsModel.inventory_texts(object(), "root speasy")


def test_word_scores_go_by_the_paths_of_the_texts(mounted):
    inventory, path = mounted
    outer = store.Inventory()
    outer.attach("speasy", inventory)
    texts = ProductsModel.inventory_texts(outer, "root")
    scores = ProductsModel.inventory_word_scores(outer, "root", "density")
    assert scores and set(scores) <= set(texts) and all("root speasy cda " in path for path in scores)
    assert sorted(scores.values()) == sorted(score for _, score in outer.bm25("density"))
    assert ProductsModel.inventory_word_scores(outer, "root", "zzzz") == {}
    with pytest.raises(TypeError, match="Inventory"):
        ProductsModel.inventory_word_scores(None, "root", "density")


def test_nodes_can_be_read_while_the_inventory_changes(qtbot, mounted):
    """Contents are read on first use from any thread; the GUI thread moves the inventory meanwhile."""
    inventory, path = mounted
    stop, errors = threading.Event(), []
    nodes = ProductsModel.node([*path, "cda", "ACE", "fgm"]).children_nodes()

    def read():
        while not stop.is_set():
            for node in nodes:
                if node.metadata("units") != "nT" or "nT" not in node.raw_text():
                    errors.append(node.metadata())

    threads = [threading.Thread(target=read) for _ in range(4)]
    for t in threads:
        t.start()
    for i in range(200):
        inventory.attach("other", _inventory_store({"X": {"y": {f"p{i}": {}}}}, "other"))
        _flush(2)
    stop.set()
    for t in threads:
        t.join()
    assert errors == []


def test_the_view_creates_no_node_at_rest(qtbot, mounted):
    _, path = mounted
    view = ProductsView()
    qtbot.addWidget(view)
    view.show()
    qtbot.wait(300)
    assert _nodes(path) == 1


def test_a_search_asked_as_another_one_ends_loses_neither(qtbot, mounted):
    _, path = mounted
    first, second = (ProductsFlatFilterModel(ProductsModel.instance()) for _ in range(2))
    for model in (first, second):
        _search(qtbot, model, "zzzzz")
    first.set_query(QueryParser.parse("units:cm-3"))
    time.sleep(0.2)  # done in the background, not delivered yet: the event loop didn't run
    second.set_query(QueryParser.parse("units:keV"))
    qtbot.waitUntil(lambda: not first.searching() and not second.searching(), timeout=5000)
    assert _products(first, path) == {"ACE/swe/density"}
    assert _products(second, path) == {"MMS1/fpi/ions"}


def test_a_provider_arriving_during_a_search_keeps_the_query(qtbot, mounted):
    inventory, path = mounted
    proxy = _tree_filter()
    _search(qtbot, proxy, "units:nT")
    proxy.set_query(QueryParser.parse("units:keV"))
    inventory.attach("other", _inventory_store({"X": {"y": {"p": dict(units="keV")}}}, "other"))
    _flush(3)
    qtbot.waitUntil(lambda: not proxy.searching(), timeout=5000)
    assert {p.split("/", 1)[1] for p in _shown(proxy)} == {"cda/MMS1/fpi/ions", "other/X/y/p"}


def test_folders_stay_while_the_search_runs_again(qtbot, mounted):
    inventory, path = mounted
    proxy = _tree_filter()
    _search(qtbot, proxy, "units:nT provider:cda")
    before = _shown(proxy)
    ProductsModel.instance().add_node([f"plugin_{uuid.uuid4().hex[:8]}"], ProductsModelNode("p"))
    assert proxy.searching()
    for row in range(ProductsModel.instance().rowCount()):
        index = ProductsModel.instance().index(row, 0)
        ProductsModel.instance().dataChanged.emit(index, index)
    assert _shown(proxy) == before

#include <gtest/gtest.h>
#include "documentcanvas.h"
#include <cad/storage/documentimpl.h>
#include <cad/storage/storagemanagerimpl.h>

#include <cad/operations/entitybuilder.h>
#include <cad/operations/documentoperation.h>
#include <cad/meta/layer.h>
#include <cad/operations/layerops.h>
#include <cad/primitive/line.h>
#include "drawitems/lcvdrawitem.h"
#include "painters/recordingadapter.h"
#include <limits>

TEST(DocumentCanvasTest, DisplayOptionsPreserveDefaultsAndInvalidateCachedGeometry) {
    auto document = std::make_shared<lc::storage::DocumentImpl>(
        std::make_shared<lc::storage::StorageManagerImpl>());
    auto canvas = std::make_shared<lc::viewer::DocumentCanvas>(document);
    auto builder = std::make_shared<lc::operation::EntityBuilder>(document);
    auto line = std::make_shared<lc::entity::Line>(
        lc::geo::Coordinate(1,1), lc::geo::Coordinate(8,1), document->layerByName("0"));
    builder->appendEntity(line); builder->execute();
    struct CacheProbe : lc::viewer::render::RecordingAdapter {
        std::vector<unsigned long> invalidated;
        bool isCachingEnabled() override { return true; }
        void deleteEntityCached(unsigned long id) override { invalidated.push_back(id); }
    } cache;
    canvas->setPainter(&cache);
    canvas->setImageOutline(false);
    EXPECT_EQ((std::vector<unsigned long>{line->id()}),cache.invalidated);
    canvas->setImageOutline(false);
    EXPECT_EQ(1u,cache.invalidated.size());
    EXPECT_THROW(canvas->setEntityOpacityScale(-1),std::invalid_argument);
    EXPECT_THROW(canvas->setEntityOpacityScale(std::numeric_limits<double>::quiet_NaN()),std::invalid_argument);
    canvas->setEntityOpacityScale(1);
    EXPECT_EQ(2u,cache.invalidated.size());
    canvas->setEntityOpacityScale(.9);
    EXPECT_EQ(3u,cache.invalidated.size());
    canvas->setPainter(nullptr);
    lc::viewer::render::RecordingAdapter painter({},lc::viewer::render::RecordingAdapter::Coordinates::Cad);
    painter.new_device_size(10,10); painter.translate(0,10);
    canvas->newDeviceSize(10,10);
    canvas->render(painter,lc::viewer::VIEWER_DOCUMENT);
    ASSERT_FALSE(painter.recorder().commands().empty());
    EXPECT_DOUBLE_EQ(.9,painter.recorder().commands().front().state.rgba[3]);
    painter.clear(0,0,0); canvas->setEntityOpacityScale(1);
    canvas->render(painter,lc::viewer::VIEWER_DOCUMENT);
    ASSERT_FALSE(painter.recorder().commands().empty());
    EXPECT_DOUBLE_EQ(1,painter.recorder().commands().front().state.rgba[3]);
}

TEST(SelectionTest, MutatorsNotifyObservers) {
    auto document = std::make_shared<lc::storage::DocumentImpl>(
        std::make_shared<lc::storage::StorageManagerImpl>());
    auto canvas = std::make_shared<lc::viewer::DocumentCanvas>(document);
    auto builder = std::make_shared<lc::operation::EntityBuilder>(document);
    builder->appendEntity(std::make_shared<lc::entity::Line>(
        lc::geo::Coordinate(0, 0), lc::geo::Coordinate(0, 10), document->layerByName("0")));
    builder->execute();
    struct Counter : Nano::Observer {
        int count = 0;
        void changed() { ++count; }
    } counter;
    canvas->selectionChanged().connect<Counter, &Counter::changed>(counter);
    canvas->selectAll();
    EXPECT_EQ(canvas->selectedEntities().asVector().size(), 1u);
    EXPECT_EQ(counter.count, 1);
    canvas->removeSelection();
    EXPECT_TRUE(canvas->selectedEntities().asVector().empty());
    EXPECT_EQ(counter.count, 2);
    canvas->inverseSelection();
    EXPECT_EQ(canvas->selectedEntities().asVector().size(), 1u);
    EXPECT_EQ(counter.count, 3);
}

TEST(SelectionTest, NormalSelection) {
    auto storageManager = std::make_shared<lc::storage::StorageManagerImpl>();
    auto document = std::make_shared<lc::storage::DocumentImpl>(storageManager);
    auto docCanvas = std::make_shared<lc::viewer::DocumentCanvas>(document);

    auto layer = std::make_shared<lc::meta::Layer>();
    std::shared_ptr<lc::operation::AddLayer> al = std::make_shared<lc::operation::AddLayer>(document, layer);
    al->execute();

    auto builder = std::make_shared<lc::operation::EntityBuilder>(document);
    builder->appendEntity(std::make_shared<lc::entity::Line>(lc::geo::Coordinate(0,0,0), lc::geo::Coordinate(0, 10, 0), layer));
    builder->appendEntity(std::make_shared<lc::entity::Line>(lc::geo::Coordinate(10,0,0), lc::geo::Coordinate(10, 10, 0), layer));
    builder->execute();

    docCanvas->makeSelection(0, 0, 5, 10, true);
    docCanvas->closeSelection();

    EXPECT_EQ(1, docCanvas->selectedDrawables().size());

    unsigned int i = 0;

    docCanvas->entityContainer().each<const lc::entity::CADEntity>([&](lc::entity::CADEntity_CSPtr di) {
        if(docCanvas->getDrawable(di)->selected()) {
            i++;
        }
    });

    EXPECT_TRUE(i == docCanvas->selectedDrawables().size());
}

TEST(SelectionTest, IntersectionSelection) {
    auto storageManager = std::make_shared<lc::storage::StorageManagerImpl>();
    auto document = std::make_shared<lc::storage::DocumentImpl>(storageManager);
    auto docCanvas = std::make_shared<lc::viewer::DocumentCanvas>(document);

    auto layer = std::make_shared<lc::meta::Layer>();
    std::shared_ptr<lc::operation::AddLayer> al = std::make_shared<lc::operation::AddLayer>(document, layer);
    al->execute();

    auto builder = std::make_shared<lc::operation::EntityBuilder>(document);
    builder->appendEntity(std::make_shared<lc::entity::Line>(lc::geo::Coordinate(0,0,0), lc::geo::Coordinate(0, 10, 0), layer));
    builder->appendEntity(std::make_shared<lc::entity::Line>(lc::geo::Coordinate(10,0,0), lc::geo::Coordinate(10, 10, 0), layer));
    builder->execute();

    docCanvas->makeSelection(0, 0, 5, 5, false);
    docCanvas->closeSelection();

    EXPECT_EQ(1, docCanvas->selectedDrawables().size());

    unsigned int i = 0;

    docCanvas->entityContainer().each<const lc::entity::CADEntity>([&](lc::entity::CADEntity_CSPtr di) {
        if(docCanvas->getDrawable(di)->selected()) {
            i++;
        }
    });

    EXPECT_TRUE(i == docCanvas->selectedDrawables().size());
}

TEST(SelectionTest, AddToSelection) {
    auto storageManager = std::make_shared<lc::storage::StorageManagerImpl>();
    auto document = std::make_shared<lc::storage::DocumentImpl>(storageManager);
    auto docCanvas = std::make_shared<lc::viewer::DocumentCanvas>(document);

    auto layer = std::make_shared<lc::meta::Layer>();
    std::shared_ptr<lc::operation::AddLayer> al = std::make_shared<lc::operation::AddLayer>(document, layer);
    al->execute();

    auto builder = std::make_shared<lc::operation::EntityBuilder>(document);
    builder->appendEntity(std::make_shared<lc::entity::Line>(lc::geo::Coordinate(0,0,0), lc::geo::Coordinate(0, 10, 0), layer));
    builder->appendEntity(std::make_shared<lc::entity::Line>(lc::geo::Coordinate(10,0,0), lc::geo::Coordinate(10, 10, 0), layer));
    builder->execute();

    docCanvas->makeSelection(0, 0, 1, 1, false);
    docCanvas->closeSelection();

    docCanvas->makeSelection(9, 0, 1, 1, false);
    docCanvas->closeSelection();

    EXPECT_EQ(2, docCanvas->selectedDrawables().size());

    unsigned int i = 0;

    docCanvas->entityContainer().each<const lc::entity::CADEntity>([&](lc::entity::CADEntity_CSPtr di) {
        if(docCanvas->getDrawable(di)->selected()) {
            i++;
        }
    });

    EXPECT_TRUE(i == docCanvas->selectedDrawables().size());
}

TEST(SelectionTest, Reselect) {
    auto storageManager = std::make_shared<lc::storage::StorageManagerImpl>();
    auto document = std::make_shared<lc::storage::DocumentImpl>(storageManager);
    auto docCanvas = std::make_shared<lc::viewer::DocumentCanvas>(document);

    auto layer = std::make_shared<lc::meta::Layer>();
    std::shared_ptr<lc::operation::AddLayer> al = std::make_shared<lc::operation::AddLayer>(document, layer);
    al->execute();

    auto builder = std::make_shared<lc::operation::EntityBuilder>(document);
    builder->appendEntity(std::make_shared<lc::entity::Line>(lc::geo::Coordinate(0,0,0), lc::geo::Coordinate(0, 10, 0), layer));
    builder->appendEntity(std::make_shared<lc::entity::Line>(lc::geo::Coordinate(10,0,0), lc::geo::Coordinate(10, 10, 0), layer));
    builder->execute();

    docCanvas->makeSelection(0, 0, 10, 1, false);
    docCanvas->closeSelection();

    docCanvas->makeSelection(9, 0, 1, 1, false);
    docCanvas->closeSelection();

    EXPECT_EQ(1, docCanvas->selectedDrawables().size());

    unsigned int i = 0;

    docCanvas->entityContainer().each<const lc::entity::CADEntity>([&](lc::entity::CADEntity_CSPtr di) {
        if(docCanvas->getDrawable(di)->selected()) {
            i++;
        }
    });

    EXPECT_TRUE(i == docCanvas->selectedDrawables().size());
}

TEST(SelectionTest, ClearSelection) {
    auto storageManager = std::make_shared<lc::storage::StorageManagerImpl>();
    auto document = std::make_shared<lc::storage::DocumentImpl>(storageManager);
    auto docCanvas = std::make_shared<lc::viewer::DocumentCanvas>(document);

    auto layer = std::make_shared<lc::meta::Layer>();
    std::shared_ptr<lc::operation::AddLayer> al = std::make_shared<lc::operation::AddLayer>(document, layer);
    al->execute();

    auto builder = std::make_shared<lc::operation::EntityBuilder>(document);
    builder->appendEntity(std::make_shared<lc::entity::Line>(lc::geo::Coordinate(0,0,0), lc::geo::Coordinate(0, 10, 0), layer));
    builder->appendEntity(std::make_shared<lc::entity::Line>(lc::geo::Coordinate(10,0,0), lc::geo::Coordinate(10, 10, 0), layer));
    builder->execute();

    docCanvas->makeSelection(0, 0, 1, 1, false);
    docCanvas->closeSelection();

    docCanvas->makeSelection(9, 0, 1, 1, false);
    docCanvas->closeSelection();

    EXPECT_EQ(2, docCanvas->selectedDrawables().size());

    unsigned int i = 0;

    docCanvas->entityContainer().each<const lc::entity::CADEntity>([&](lc::entity::CADEntity_CSPtr di) {
        if(docCanvas->getDrawable(di)->selected()) {
            i++;
        }
    });

    EXPECT_TRUE(i == docCanvas->selectedDrawables().size());
}

TEST(SelectionTest, Deselect) {
    auto storageManager = std::make_shared<lc::storage::StorageManagerImpl>();
    auto document = std::make_shared<lc::storage::DocumentImpl>(storageManager);
    auto docCanvas = std::make_shared<lc::viewer::DocumentCanvas>(document);

    auto layer = std::make_shared<lc::meta::Layer>();
    std::shared_ptr<lc::operation::AddLayer> al = std::make_shared<lc::operation::AddLayer>(document, layer);
    al->execute();

    auto builder = std::make_shared<lc::operation::EntityBuilder>(document);
    builder->appendEntity(std::make_shared<lc::entity::Line>(lc::geo::Coordinate(0,0,0), lc::geo::Coordinate(0, 10, 0), layer));
    builder->appendEntity(std::make_shared<lc::entity::Line>(lc::geo::Coordinate(10,0,0), lc::geo::Coordinate(10, 10, 0), layer));
    builder->execute();

    docCanvas->makeSelection(0, 0, 1, 1, false);
    docCanvas->makeSelection(-1, -1, 0, 0, false);
    docCanvas->closeSelection();

    EXPECT_EQ(0, docCanvas->selectedDrawables().size());

    unsigned int i = 0;

    docCanvas->entityContainer().each<const lc::entity::CADEntity>([&](lc::entity::CADEntity_CSPtr di) {
        if(docCanvas->getDrawable(di)->selected()) {
            i++;
        }
    });

    EXPECT_TRUE(i == docCanvas->selectedDrawables().size());
}

TEST(SelectionTest, DeselectAddTo) {
    auto storageManager = std::make_shared<lc::storage::StorageManagerImpl>();
    auto document = std::make_shared<lc::storage::DocumentImpl>(storageManager);
    auto docCanvas = std::make_shared<lc::viewer::DocumentCanvas>(document);

    auto layer = std::make_shared<lc::meta::Layer>();
    std::shared_ptr<lc::operation::AddLayer> al = std::make_shared<lc::operation::AddLayer>(document, layer);
    al->execute();

    auto builder = std::make_shared<lc::operation::EntityBuilder>(document);
    builder->appendEntity(std::make_shared<lc::entity::Line>(lc::geo::Coordinate(0,0,0), lc::geo::Coordinate(0, 10, 0), layer));
    builder->appendEntity(std::make_shared<lc::entity::Line>(lc::geo::Coordinate(10,0,0), lc::geo::Coordinate(10, 10, 0), layer));
    builder->execute();

    docCanvas->makeSelection(0, 0, 1, 1, false);
    docCanvas->closeSelection();

    docCanvas->makeSelection(9, 0, 1, 1, false);
    docCanvas->makeSelection(11, 0, 0, 0, false);
    docCanvas->closeSelection();

    EXPECT_EQ(1, docCanvas->selectedDrawables().size());

    unsigned int i = 0;

    docCanvas->entityContainer().each<const lc::entity::CADEntity>([&](lc::entity::CADEntity_CSPtr di) {
        if(docCanvas->getDrawable(di)->selected()) {
            i++;
        }
    });

    EXPECT_TRUE(i == docCanvas->selectedDrawables().size());
}

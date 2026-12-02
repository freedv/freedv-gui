#include <deque>
#include <functional>
#include <mutex>
#include <vector>
#include "../ActionQueue.h"
#include "../../../test/UnitTestCommon.h"

// The FreeDV Reporter window queues what the server tells it and runs it on
// the UI thread, in the order it arrived. An action can pump the event loop,
// and so run the queue again from inside itself.

namespace {

struct Action
{
    int id = 0;
    std::function<void(Action&)> fn;
};

struct Fixture
{
    std::deque<Action> queue;
    std::mutex mtx;
    std::vector<int> ran;

    // Adds an action that records that it ran, then does whatever else it's given.
    void add(int id, std::function<void()> also = nullptr)
    {
        Action action;
        action.id = id;
        action.fn = [this, also](Action& self) {
            ran.push_back(self.id);
            if (also) also();
        };
        std::unique_lock<std::mutex> lk(mtx);
        queue.push_back(std::move(action));
    }

    // Runs the queue, reporting rather than dying if an empty action is called.
    bool run()
    {
        try
        {
            RunQueuedActions(queue, mtx);
            return true;
        }
        catch (std::bad_function_call const&)
        {
            std::cout << "[an action with nothing to run was called] ";
            return false;
        }
    }

    bool ranInOrder(std::vector<int> const& expected)
    {
        if (ran != expected)
        {
            std::cout << "[ran";
            for (int id : ran) std::cout << " " << id;
            std::cout << "; expected";
            for (int id : expected) std::cout << " " << id;
            std::cout << "] ";
            return false;
        }
        if (!queue.empty())
        {
            std::cout << "[" << queue.size() << " left in the queue] ";
            return false;
        }
        return true;
    }
};

bool runsEachActionOnceInOrder()
{
    Fixture f;
    f.add(1);
    f.add(2);
    f.add(3);
    return f.run() && f.ranInOrder({ 1, 2, 3 });
}

bool runsNothingWhenEmpty()
{
    Fixture f;
    return f.run() && f.ranInOrder({});
}

// An action queued by one that's running is run in the same pass.
bool runsActionsQueuedWhileRunning()
{
    Fixture f;
    f.add(1, [&f]() { f.add(3); });
    f.add(2);
    return f.run() && f.ranInOrder({ 1, 2, 3 });
}

// An action that pumps the event loop (a modal dialog, say) lets the queue run
// again inside it. The nested run takes the rest of the queue -- not the action
// already running, which would leave it calling an emptied std::function -- and
// the outer run then finds nothing left, rather than removing an action unrun.
bool survivesBeingRunFromInsideAnAction()
{
    Fixture f;
    bool nestedOk = true;
    f.add(1, [&f, &nestedOk]() { nestedOk = f.run(); });
    f.add(2);
    f.add(3);
    return f.run() && nestedOk && f.ranInOrder({ 1, 2, 3 });
}

// The same, with more queued after the nested run: the outer run carries on.
bool carriesOnAfterANestedRun()
{
    Fixture f;
    bool nestedOk = true;
    f.add(1, [&f, &nestedOk]() {
        nestedOk = f.run();
        f.add(4);
    });
    f.add(2);
    f.add(3);
    return f.run() && nestedOk && f.ranInOrder({ 1, 2, 3, 4 });
}

}

int main()
{
    executeTestCase("runsEachActionOnceInOrder", runsEachActionOnceInOrder);
    executeTestCase("runsNothingWhenEmpty", runsNothingWhenEmpty);
    executeTestCase("runsActionsQueuedWhileRunning", runsActionsQueuedWhileRunning);
    executeTestCase("survivesBeingRunFromInsideAnAction", survivesBeingRunFromInsideAnAction);
    executeTestCase("carriesOnAfterANestedRun", carriesOnAfterANestedRun);
    return testResult();
}
